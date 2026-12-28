// Xbox 360 Recomp - Android, Marco 1a: extrator de executável (v0.2.2).
//
// Marco 0 provou a toolchain no aparelho (2026-12-27). Agora o app extrai,
// da ISO do dono escolhida no seletor do Android, SOMENTE default.xex e
// módulos *.xex/*.dll para um ZIP compartilhável num toque. Os dados do
// jogo nunca saem do aparelho; a ISO não é copiada (leitura aleatória).
//
// Regra do projeto: veredito NA TELA em PT-BR, log num toque ou em arquivo
// visível (Android/data/br.cleilton.xbox360recomp/files/), um teste decide.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>
#include <rex/app/app.h>
#include <rex/logging/log_category.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>

#include "xdvdfs.h"

#ifdef __ANDROID__
#include <jni.h>
// Exportadas pelo SDL3 (libSDL3.so, sempre no APK do SDK).
extern "C" void* SDL_GetAndroidJNIEnv();
extern "C" void* SDL_GetAndroidActivity();
#endif

// SDL3: seletor de arquivos (SAF no Android, devolve content:// URI) e
// leitura aleatória dessa URI. Declaradas aqui para não depender do
// caminho dos headers no build do SDK.
struct SDL_IOStream;
extern "C" {
using SDL_DialogFileCallback = void (*)(void*, const char* const*, int);
struct SDL_DialogFileFilter {
  const char* name;
  const char* pattern;
};
void SDL_ShowOpenFileDialog(SDL_DialogFileCallback callback, void* userdata, void* window,
                            const SDL_DialogFileFilter* filters, int nfilters,
                            const char* default_location, bool allow_many);
SDL_IOStream* SDL_IOFromFile(const char* file, const char* mode);
int64_t SDL_SeekIO(SDL_IOStream* context, int64_t offset, int whence);
size_t SDL_ReadIO(SDL_IOStream* context, void* ptr, size_t size);
bool SDL_CloseIO(SDL_IOStream* context);
const char* SDL_GetError();
}

namespace {

std::mutex g_log_mutex;
std::filesystem::path g_log_path;
std::atomic<int> g_frames{0};

std::mutex g_state_mutex;
std::vector<std::string> g_status_lines;
std::string g_zip_path;
std::atomic<bool> g_busy{false};
std::atomic<int> g_progress_pct{-1};
std::string g_pending_uri;
std::atomic<bool> g_has_pending_uri{false};

std::filesystem::path LogDir() {
  if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
    return std::filesystem::path(xdg);
  }
  return std::filesystem::current_path();
}

void MarcoLog(const std::string& line) {
  std::lock_guard lock(g_log_mutex);
  if (g_log_path.empty()) {
    g_log_path = LogDir() / "marco1a-log.txt";
  }
  std::ofstream out(g_log_path, std::ios::app);
  if (out) {
    out << line << "\n";
    out.flush();
  }
  REXLOG_INFO("[marco1a] {}", line);
}

void Status(const std::string& line) {
  MarcoLog(line);
  std::lock_guard lock(g_state_mutex);
  g_status_lines.push_back(line);
  if (g_status_lines.size() > 40) g_status_lines.erase(g_status_lines.begin());
}

std::string ReadLogFile() {
  std::lock_guard lock(g_log_mutex);
  std::ifstream in(g_log_path);
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (text.size() > 60000) text = text.substr(text.size() - 60000);
  return text;
}

std::string HumanSize(uint64_t bytes) {
  char buf[64];
  if (bytes >= 1024ull * 1024)
    std::snprintf(buf, sizeof(buf), "%.1f MB", double(bytes) / (1024.0 * 1024.0));
  else if (bytes >= 1024)
    std::snprintf(buf, sizeof(buf), "%.1f KB", double(bytes) / 1024.0);
  else
    std::snprintf(buf, sizeof(buf), "%llu bytes", (unsigned long long)bytes);
  return buf;
}

// ---------------- Extração (thread de trabalho) ----------------

void ExtractWorker(std::string uri) {
  g_busy = true;
  g_progress_pct = 0;
  {
    std::lock_guard lock(g_state_mutex);
    g_zip_path.clear();
  }
  Status("abrindo a ISO escolhida (sem copiar o arquivo)...");
  SDL_IOStream* io = SDL_IOFromFile(uri.c_str(), "rb");
  if (!io) {
    Status(std::string("ERRO: não consegui abrir o arquivo escolhido: ") + SDL_GetError());
    g_busy = false;
    g_progress_pct = -1;
    return;
  }
  const int64_t iso_size = SDL_SeekIO(io, 0, 2 /*SEEK_END*/);
  Status("ISO aberta: " + HumanSize(uint64_t(iso_size > 0 ? iso_size : 0)) + " (" +
         std::to_string(iso_size > 0 ? iso_size : 0) + " bytes exatos)");

  auto reader = [&](uint64_t offset, void* dst, size_t len) {
    if (SDL_SeekIO(io, int64_t(offset), 0 /*SEEK_SET*/) < 0) return false;
    auto* out = static_cast<uint8_t*>(dst);
    while (len > 0) {
      const size_t got = SDL_ReadIO(io, out, len);
      if (got == 0) return false;
      out += got;
      len -= got;
    }
    return true;
  };

  xdvdfs::Volume volume;
  std::string error;
  const uint64_t file_size = iso_size > 0 ? uint64_t(iso_size) : 0;
  if (!xdvdfs::OpenVolume(reader, file_size, volume, error,
                          [](const std::string& line) { Status(line); })) {
    Status("ERRO: " + error);
    SDL_CloseIO(io);
    g_busy = false;
    g_progress_pct = -1;
    return;
  }
  std::vector<xdvdfs::Entry> wanted;
  uint64_t total = 0;
  for (const auto& e : volume.entries) {
    if (!e.is_dir && xdvdfs::IsExecutable(e.path)) {
      wanted.push_back(e);
      total += e.size;
    }
  }
  Status("disco reconhecido: " + std::to_string(volume.entries.size()) +
         " entradas, " + std::to_string(wanted.size()) + " executável(is), " +
         HumanSize(total) + " para extrair");
  if (!xdvdfs::HasDefaultXex(volume)) {
    Status("ERRO: não achei o default.xex na raiz do disco. "
           "Confira se a ISO é mesmo de um jogo de Xbox 360.");
    SDL_CloseIO(io);
    g_busy = false;
    g_progress_pct = -1;
    return;
  }

  const std::filesystem::path zip_path = LogDir() / "executavel-xbox360.zip";
  std::fstream zip(zip_path, std::ios::binary | std::ios::out | std::ios::trunc);
  if (!zip) {
    Status("ERRO: não consegui criar o ZIP em " + zip_path.string());
    SDL_CloseIO(io);
    g_busy = false;
    g_progress_pct = -1;
    return;
  }
  xdvdfs::ZipStoreWriter writer([&](const void* data, size_t len) {
    zip.write(static_cast<const char*>(data), std::streamsize(len));
    return zip.good();
  });
  auto patch_crc = [&](uint64_t pos, uint32_t crc) {
    const std::streampos here = zip.tellp();
    zip.seekp(std::streampos(pos));
    char bytes[4] = {char(crc), char(crc >> 8), char(crc >> 16), char(crc >> 24)};
    zip.write(bytes, 4);
    zip.seekp(here);
    return zip.good();
  };

  std::string manifest =
      "Executável extraído da ISO do dono pelo Xbox 360 Recomp (Marco 1a).\n"
      "Somente default.xex e módulos .xex/.dll; nenhum dado do jogo.\n\n";
  uint64_t done_total = 0;
  std::vector<uint8_t> chunk(256 * 1024);
  bool ok = true;
  for (const auto& e : wanted) {
    Status("extraindo " + e.path + " (" + HumanSize(e.size) + ")...");
    if (!writer.BeginFile(e.path, e.size)) {
      Status("ERRO: arquivo grande demais para o ZIP: " + e.path);
      ok = false;
      break;
    }
    xdvdfs::Sha256 sha;
    uint32_t done = 0;
    while (done < e.size) {
      const size_t take = std::min<size_t>(chunk.size(), e.size - done);
      if (!reader(volume.base + uint64_t(e.sector) * xdvdfs::kSectorSize + done,
                  chunk.data(), take)) {
        Status("ERRO: falha lendo " + e.path + " da ISO (arquivo incompleto?)");
        ok = false;
        break;
      }
      sha.Update(chunk.data(), take);
      if (!writer.WriteChunk(chunk.data(), take)) {
        Status("ERRO: falha gravando o ZIP (sem espaço no aparelho?)");
        ok = false;
        break;
      }
      done += uint32_t(take);
      done_total += take;
      if (total > 0) g_progress_pct = int(done_total * 100 / total);
    }
    if (!ok) break;
    if (!writer.EndFile(patch_crc)) {
      Status("ERRO: falha fechando " + e.path + " no ZIP");
      ok = false;
      break;
    }
    const std::string digest = sha.HexDigest();
    Status("OK " + e.path + " - " + HumanSize(e.size) + " - sha256 " + digest);
    manifest += e.path + "  " + std::to_string(e.size) + " bytes  sha256 " + digest + "\n";
  }
  if (ok) {
    ok = writer.BeginFile("LEIA-ME.txt", uint32_t(manifest.size())) &&
         writer.WriteChunk(reinterpret_cast<const uint8_t*>(manifest.data()),
                           manifest.size()) &&
         writer.EndFile(patch_crc) && writer.Finish();
    if (!ok) Status("ERRO: falha finalizando o ZIP");
  }
  zip.flush();
  zip.close();
  SDL_CloseIO(io);
  g_progress_pct = -1;
  g_busy = false;
  if (ok) {
    {
      std::lock_guard lock(g_state_mutex);
      g_zip_path = zip_path.string();
    }
    Status("PRONTO: ZIP criado com " + std::to_string(wanted.size()) +
           " executável(is). Toque em Compartilhar ZIP e mande no chat do projeto.");
    Status("ZIP em: " + zip_path.string());
  }
}

void OnFileChosen(void*, const char* const* filelist, int) {
  if (!filelist) {
    Status(std::string("ERRO no seletor de arquivos: ") + SDL_GetError());
    return;
  }
  if (!filelist[0]) {
    Status("seleção cancelada - toque em Extrair quando quiser");
    return;
  }
  {
    std::lock_guard lock(g_state_mutex);
    g_pending_uri = filelist[0];
  }
  g_has_pending_uri = true;
}

void OpenIsoPicker() {
  static const SDL_DialogFileFilter kFilters[] = {
      {"Imagem ISO do jogo", "iso"},
      {"Todos os arquivos", "*"},
  };
  Status("abrindo o seletor: escolha a ISO do Enemy Front");
  SDL_ShowOpenFileDialog(&OnFileChosen, nullptr, nullptr, kFilters, 2, nullptr, false);
}

// ---------------- Compartilhar (JNI) ----------------

#ifdef __ANDROID__
bool JniFailed(JNIEnv* env) {
  if (env->ExceptionCheck()) {
    env->ExceptionClear();
    return true;
  }
  return false;
}
#endif

bool ShareText(const std::string& text, const std::string& title) {
#ifdef __ANDROID__
  auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (!env || !activity) return false;
  jclass intent_cls = env->FindClass("android/content/Intent");
  jobject intent = env->NewObject(
      intent_cls, env->GetMethodID(intent_cls, "<init>", "(Ljava/lang/String;)V"),
      env->NewStringUTF("android.intent.action.SEND"));
  env->CallObjectMethod(
      intent,
      env->GetMethodID(intent_cls, "setType", "(Ljava/lang/String;)Landroid/content/Intent;"),
      env->NewStringUTF("text/plain"));
  env->CallObjectMethod(
      intent,
      env->GetMethodID(intent_cls, "putExtra",
                       "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;"),
      env->NewStringUTF("android.intent.extra.TEXT"), env->NewStringUTF(text.c_str()));
  jobject chooser = env->CallStaticObjectMethod(
      intent_cls,
      env->GetStaticMethodID(intent_cls, "createChooser",
                             "(Landroid/content/Intent;Ljava/lang/CharSequence;)"
                             "Landroid/content/Intent;"),
      intent, env->NewStringUTF(title.c_str()));
  env->CallVoidMethod(activity,
                      env->GetMethodID(env->GetObjectClass(activity), "startActivity",
                                       "(Landroid/content/Intent;)V"),
                      chooser);
  return !JniFailed(env);
#else
  (void)text;
  (void)title;
  return false;
#endif
}

// Publica o ZIP em Downloads via MediaStore (sem permissão) e compartilha
// o content:// URI resultante com grant de leitura.
bool ShareZip(const std::string& zip_path) {
#ifdef __ANDROID__
  auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (!env || !activity) return false;
  jclass activity_cls = env->GetObjectClass(activity);
  jobject resolver = env->CallObjectMethod(
      activity, env->GetMethodID(activity_cls, "getContentResolver",
                                 "()Landroid/content/ContentResolver;"));
  jclass resolver_cls = env->GetObjectClass(resolver);

  jclass values_cls = env->FindClass("android/content/ContentValues");
  jobject values = env->NewObject(values_cls, env->GetMethodID(values_cls, "<init>", "()V"));
  jmethodID put = env->GetMethodID(values_cls, "put",
                                   "(Ljava/lang/String;Ljava/lang/String;)V");
  env->CallVoidMethod(values, put, env->NewStringUTF("_display_name"),
                      env->NewStringUTF("executavel-xbox360.zip"));
  env->CallVoidMethod(values, put, env->NewStringUTF("mime_type"),
                      env->NewStringUTF("application/zip"));
  env->CallVoidMethod(values, put, env->NewStringUTF("relative_path"),
                      env->NewStringUTF("Download"));

  jclass downloads_cls = env->FindClass("android/provider/MediaStore$Downloads");
  jfieldID ext_uri_field = env->GetStaticFieldID(downloads_cls, "EXTERNAL_CONTENT_URI",
                                                 "Landroid/net/Uri;");
  jobject collection = env->GetStaticObjectField(downloads_cls, ext_uri_field);
  jobject item_uri = env->CallObjectMethod(
      resolver,
      env->GetMethodID(resolver_cls, "insert",
                       "(Landroid/net/Uri;Landroid/content/ContentValues;)Landroid/net/Uri;"),
      collection, values);
  if (!item_uri || JniFailed(env)) return false;

  jobject stream = env->CallObjectMethod(
      resolver,
      env->GetMethodID(resolver_cls, "openOutputStream",
                       "(Landroid/net/Uri;)Ljava/io/OutputStream;"),
      item_uri);
  if (!stream || JniFailed(env)) return false;
  std::ifstream in(zip_path, std::ios::binary);
  if (!in) return false;
  jclass stream_cls = env->GetObjectClass(stream);
  jmethodID write = env->GetMethodID(stream_cls, "write", "([BII)V");
  std::vector<char> buf(256 * 1024);
  jbyteArray jbuf = env->NewByteArray(jint(buf.size()));
  while (in) {
    in.read(buf.data(), std::streamsize(buf.size()));
    const std::streamsize got = in.gcount();
    if (got <= 0) break;
    env->SetByteArrayRegion(jbuf, 0, jint(got), reinterpret_cast<const jbyte*>(buf.data()));
    env->CallVoidMethod(stream, write, jbuf, 0, jint(got));
    if (JniFailed(env)) return false;
  }
  env->CallVoidMethod(stream, env->GetMethodID(stream_cls, "close", "()V"));
  if (JniFailed(env)) return false;

  jclass intent_cls = env->FindClass("android/content/Intent");
  jobject intent = env->NewObject(
      intent_cls, env->GetMethodID(intent_cls, "<init>", "(Ljava/lang/String;)V"),
      env->NewStringUTF("android.intent.action.SEND"));
  env->CallObjectMethod(
      intent,
      env->GetMethodID(intent_cls, "setType", "(Ljava/lang/String;)Landroid/content/Intent;"),
      env->NewStringUTF("application/zip"));
  env->CallObjectMethod(
      intent,
      env->GetMethodID(intent_cls, "putExtra",
                       "(Ljava/lang/String;Landroid/os/Parcelable;)"
                       "Landroid/content/Intent;"),
      env->NewStringUTF("android.intent.extra.STREAM"), item_uri);
  env->CallObjectMethod(
      intent,
      env->GetMethodID(intent_cls, "addFlags", "(I)Landroid/content/Intent;"),
      1 /*FLAG_GRANT_READ_URI_PERMISSION*/);
  jobject chooser = env->CallStaticObjectMethod(
      intent_cls,
      env->GetStaticMethodID(intent_cls, "createChooser",
                             "(Landroid/content/Intent;Ljava/lang/CharSequence;)"
                             "Landroid/content/Intent;"),
      intent, env->NewStringUTF("Enviar ZIP do executável"));
  env->CallVoidMethod(activity,
                      env->GetMethodID(activity_cls, "startActivity",
                                       "(Landroid/content/Intent;)V"),
                      chooser);
  return !JniFailed(env);
#else
  (void)zip_path;
  return false;
#endif
}

// ---------------- Tela ----------------

class Marco1aDialog final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO& io) override {
    const int frames = g_frames.fetch_add(1) + 1;
    if (frames == 1) MarcoLog("primeiro quadro desenhado (overlay ImGui sobre Vulkan)");
    if (g_has_pending_uri.exchange(false)) {
      std::string uri;
      {
        std::lock_guard lock(g_state_mutex);
        uri = g_pending_uri;
      }
      std::thread(ExtractWorker, uri).detach();
    }
    // FPS honesto: média móvel do tempo real entre quadros.
    if (io.DeltaTime > 0.0f) {
      const float instant = 1.0f / io.DeltaTime;
      fps_ema_ = fps_ema_ <= 0 ? instant : fps_ema_ * 0.95f + instant * 0.05f;
    }
    io.FontGlobalScale = 1.9f;
    const ImVec2 display = io.DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(display);
    ImGui::Begin("Marco 1a", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);
    ImGui::TextUnformatted("Xbox 360 Recomp - Android (v0.2.2)");
    ImGui::TextUnformatted("Marco 1a: extrair o executável da ISO do Enemy Front");
    ImGui::Separator();

    const float button_h = 64.0f;
    const float footer_h = button_h * 2 + 24.0f;
    ImGui::BeginChild("status", ImVec2(0, display.y - footer_h - 120.0f), false);
    ImGui::Text("[OK] runtime + Vulkan desenhando - %d quadros, %.0f fps, tela %.0f x %.0f",
                frames, fps_ema_, display.x, display.y);
    {
      std::lock_guard lock(g_state_mutex);
      for (const std::string& line : g_status_lines) ImGui::TextWrapped("%s", line.c_str());
      if (g_status_lines.empty()) {
        ImGui::TextWrapped(
            "Toque em Extrair, escolha a ISO do Enemy Front e aguarde. "
            "Só o executável sai da ISO; os dados do jogo ficam no aparelho.");
      }
    }
    const int pct = g_progress_pct.load();
    if (g_busy.load() && pct >= 0) {
      ImGui::ProgressBar(pct / 100.0f, ImVec2(-1, 36));
      ImGui::Text("extraindo... %d%%", pct);
    }
    ImGui::EndChild();

    std::string zip_path;
    {
      std::lock_guard lock(g_state_mutex);
      zip_path = g_zip_path;
    }
    const float half = display.x * 0.47f;
    ImGui::BeginDisabled(g_busy.load());
    if (ImGui::Button("Extrair executável da ISO", ImVec2(half, button_h))) {
      MarcoLog("botão Extrair tocado");
      OpenIsoPicker();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(zip_path.empty() || g_busy.load());
    if (ImGui::Button("Compartilhar ZIP", ImVec2(half, button_h))) {
      MarcoLog("botão Compartilhar ZIP tocado");
      if (ShareZip(zip_path)) {
        Status("compartilhamento do ZIP aberto - escolha o chat do projeto");
      } else {
        Status("compartilhar falhou; o ZIP está em Downloads e em " + zip_path);
      }
    }
    ImGui::EndDisabled();
    if (ImGui::Button("Compartilhar log", ImVec2(half, button_h))) {
      MarcoLog("botão Compartilhar log tocado");
      if (!ShareText("Xbox 360 Recomp - Marco 1a, log:\n" + ReadLogFile(),
                     "Enviar log do Marco 1a")) {
        Status("compartilhar log falhou - arquivo em " + g_log_path.string());
      }
    }
    ImGui::SameLine();
    if (ImGui::Button("Fechar", ImVec2(half, button_h))) {
      MarcoLog("botão Fechar tocado - encerrando limpo");
      rex::app::RequestShutdown(0);
    }
    ImGui::End();
    return true;
  }

 private:
  float fps_ema_ = 0.0f;
};

class Marco1aApp final : public rex::app::App, public rex::ui::IUIEventListener {
 public:
  Marco1aApp() : App("xbox360-recomp-marco1a") {
    MarcoLog("=== Marco 1a iniciado: extrator de executável v0.2.2 ===");
  }

 protected:
  rex::AppSysRequirements GetRequirements() const override {
    rex::AppSysRequirements req;
    req.graphics_family = rex::GraphicsFamily::kXenos;
    req.ui = true;
    req.input = true;
    req.audio = false;
    return req;
  }

  rex::Result<void> OnInit() override {
    MarcoLog("runtime iniciou: janela, entrada e driver gráfico de pé");
    listener_guard_ = GetUI().AddEventListener(*this);
    GetUI().AddDialog(std::make_unique<Marco1aDialog>());
    MarcoLog("tela do extrator adicionada; aguardando quadros");
    return {};
  }

  void OnShutdown() override { MarcoLog("encerrando"); }
  void OnUIEvent(const rex::ui::UIEvent&) override {}
  void OnInputEvent(rex::InputEvent&) override {}

 private:
  rex::ScopeGuard listener_guard_;
};

}  // namespace

REX_CONSOLE_APP(Marco1aApp)
