// Xbox 360 Recomp — Android, Marco 0 (prova da toolchain, sem jogo).
//
// Regra do projeto: o veredito aparece NA TELA, em PT-BR, legível numa foto
// só, e o log sai num toque (botão Compartilhar) ou fica em arquivo visível
// (Android/data/br.cleilton.xbox360recomp/files/marco0-log.txt), mesmo se o
// app fechar antes de desenhar. Nada de adb, nada de caçar pasta.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>

#include <imgui.h>
#include <rex/app/app.h>
#include <rex/logging/log_category.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>

#ifdef __ANDROID__
#include <jni.h>
// Exportadas pelo SDL3 (libSDL3.so, sempre no APK do SDK).
extern "C" void* SDL_GetAndroidJNIEnv();
extern "C" void* SDL_GetAndroidActivity();
#endif

namespace {

std::mutex g_log_mutex;
std::filesystem::path g_log_path;
std::atomic<int> g_frames{0};
std::atomic<bool> g_runtime_ok{false};
std::string g_share_status;

std::filesystem::path LogDir() {
  // A activity do SDK aponta XDG_DATA_HOME para a pasta externa do app
  // (Android/data/<pacote>/files), visível no gerenciador de arquivos.
  if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
    return std::filesystem::path(xdg);
  }
  return std::filesystem::current_path();
}

void MarcoLog(const std::string& line) {
  std::lock_guard lock(g_log_mutex);
  if (g_log_path.empty()) {
    g_log_path = LogDir() / "marco0-log.txt";
  }
  std::ofstream out(g_log_path, std::ios::app);
  if (out) {
    out << line << "\n";
    out.flush();
  }
  REXLOG_INFO("[marco0] {}", line);
}

std::string ReadLogFile() {
  std::lock_guard lock(g_log_mutex);
  std::ifstream in(g_log_path);
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (text.size() > 60000) {
    text = text.substr(text.size() - 60000);
  }
  return text;
}

bool ShareLog() {
#ifdef __ANDROID__
  auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
  auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
  if (!env || !activity) {
    g_share_status = "compartilhar indisponível (sem activity)";
    return false;
  }
  const std::string text = "Xbox 360 Recomp — Marco 0, log:\n" + ReadLogFile();
  jclass intent_cls = env->FindClass("android/content/Intent");
  jmethodID intent_ctor = env->GetMethodID(intent_cls, "<init>", "(Ljava/lang/String;)V");
  jstring action = env->NewStringUTF("android.intent.action.SEND");
  jobject intent = env->NewObject(intent_cls, intent_ctor, action);
  jmethodID set_type = env->GetMethodID(intent_cls, "setType",
                                        "(Ljava/lang/String;)Landroid/content/Intent;");
  env->CallObjectMethod(intent, set_type, env->NewStringUTF("text/plain"));
  jmethodID put_extra = env->GetMethodID(
      intent_cls, "putExtra",
      "(Ljava/lang/String;Ljava/lang/String;)Landroid/content/Intent;");
  env->CallObjectMethod(intent, put_extra, env->NewStringUTF("android.intent.extra.TEXT"),
                        env->NewStringUTF(text.c_str()));
  jmethodID create_chooser = env->GetStaticMethodID(
      intent_cls, "createChooser",
      "(Landroid/content/Intent;Ljava/lang/CharSequence;)Landroid/content/Intent;");
  jobject chooser = env->CallStaticObjectMethod(
      intent_cls, create_chooser, intent, env->NewStringUTF("Enviar log do Marco 0"));
  jclass activity_cls = env->GetObjectClass(activity);
  jmethodID start = env->GetMethodID(activity_cls, "startActivity",
                                     "(Landroid/content/Intent;)V");
  env->CallVoidMethod(activity, start, chooser);
  if (env->ExceptionCheck()) {
    env->ExceptionClear();
    g_share_status = "compartilhar falhou — log está no arquivo indicado na tela";
    return false;
  }
  g_share_status = "compartilhamento aberto";
  return true;
#else
  g_share_status = "compartilhar só no Android";
  return false;
#endif
}

class Marco0Dialog final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO& io) override {
    const int frames = g_frames.fetch_add(1) + 1;
    if (frames == 1) {
      MarcoLog("primeiro quadro desenhado (overlay ImGui sobre Vulkan)");
    }
    if (frames == 30) {
      MarcoLog("marco0-ok: 30 quadros desenhados, toolchain provada na tela");
    }
    io.FontGlobalScale = 2.2f;
    const ImVec2 display = io.DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(display);
    ImGui::Begin("Marco 0", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse);
    ImGui::TextUnformatted("Xbox 360 Recomp — Android");
    ImGui::TextUnformatted("Marco 0: prova da toolchain (sem jogo)");
    ImGui::Separator();
    if (frames >= 30) {
      ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.3f, 1.0f), "MARCO 0: OK");
      ImGui::TextUnformatted("O runtime ReXGlue abriu e está desenhando no seu aparelho.");
    } else {
      ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.2f, 1.0f), "MARCO 0: desenhando...");
    }
    ImGui::Text("[OK] app abriu (biblioteca nativa carregou)");
    ImGui::Text("[OK] runtime iniciou (janela + entrada)");
    ImGui::Text("[OK] driver gráfico Vulkan iniciou");
    ImGui::Text("[%s] quadros desenhados: %d (%.0f fps)", frames >= 30 ? "OK" : "..", frames,
                io.Framerate);
    ImGui::Text("tela: %.0f x %.0f", display.x, display.y);
    ImGui::Separator();
    ImGui::TextWrapped("Log: %s", g_log_path.string().c_str());
    if (!g_share_status.empty()) {
      ImGui::TextWrapped("%s", g_share_status.c_str());
    }
    if (ImGui::Button("Compartilhar log", ImVec2(display.x * 0.44f, 90))) {
      MarcoLog("botão Compartilhar log tocado");
      ShareLog();
    }
    ImGui::SameLine();
    if (ImGui::Button("Fechar", ImVec2(display.x * 0.44f, 90))) {
      MarcoLog("botão Fechar tocado — encerrando limpo");
      rex::app::RequestShutdown(0);
    }
    ImGui::TextUnformatted("Se algo falhar: foto desta tela já mostra onde parou.");
    ImGui::End();
    return true;
  }
};

class Marco0App final : public rex::app::App, public rex::ui::IUIEventListener {
 public:
  Marco0App() : App("xbox360-recomp-marco0") {
    MarcoLog("=== Marco 0 iniciado: biblioteca nativa carregou ===");
  }

 protected:
  rex::AppSysRequirements GetRequirements() const override {
    rex::AppSysRequirements req;
    req.graphics_family = rex::GraphicsFamily::kXenos;  // driver Xenos -> Vulkan
    req.ui = true;
    req.input = true;
    req.audio = false;
    return req;
  }

  rex::Result<void> OnInit() override {
    MarcoLog("runtime iniciou: janela, entrada e driver gráfico de pé");
    g_runtime_ok = true;
    listener_guard_ = GetUI().AddEventListener(*this);
    GetUI().AddDialog(std::make_unique<Marco0Dialog>());
    MarcoLog("tela do veredito adicionada; aguardando quadros");
    return {};
  }

  void OnShutdown() override {
    MarcoLog(g_frames.load() >= 30 ? "encerrando: marco0-ok confirmado"
                                   : "encerrando ANTES de 30 quadros — ver linhas acima");
  }

  void OnUIEvent(const rex::ui::UIEvent& event) override {
    if (event.GetType() == rex::ui::UIEvent::Type::kTouch) {
      const auto* touch = event.As<rex::ui::TouchEvent>();
      if (touch && touch->GetAction() == rex::ui::TouchEvent::Action::kDown) {
        MarcoLog("toque recebido na tela");
      }
    }
  }
  void OnInputEvent(rex::InputEvent&) override {}

 private:
  rex::ScopeGuard listener_guard_;
};

}  // namespace

REX_CONSOLE_APP(Marco0App)
