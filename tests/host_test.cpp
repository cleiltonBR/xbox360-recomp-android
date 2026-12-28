// Teste de host do parser XDVDFS + ZIP + SHA-256 com imagens sintéticas.
// Nenhum dado de jogo real: montamos partições falsas esparsas (mapa de
// setores) em TODAS as variantes de base e provamos enumeração e extração
// byte a byte em cada uma:
//   XGD2  base 0xFD90000 (descritor em 0xFDA0000 — regressão do defeito
//         provado no aparelho em 2026-12-28: a v0.2.0 usava 0xFDA0000 como
//         BASE e procurava o descritor 0x10000 adiante, em 0xFDB0000)
//   XGD3  base 0x2080000 | GDFX/XISO base 0 | XGD1 base 0x18300000
//   XGD2 híbrido base 0x89D80000 | base desconhecida 0x4000000 (varredura)
// Compilar: g++ -std=c++17 -I src tests/host_test.cpp
#include <cassert>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "xdvdfs.h"

namespace {

using Sector = std::vector<uint8_t>;
std::map<uint64_t, Sector> g_sectors;  // deslocamento absoluto -> setor

void PutSector(uint64_t offset, const std::vector<uint8_t>& data) {
  Sector s(2048, 0);
  std::memcpy(s.data(), data.data(), std::min(data.size(), size_t(2048)));
  g_sectors[offset] = std::move(s);
}

bool Reader(uint64_t offset, void* dst, size_t len) {
  auto* out = static_cast<uint8_t*>(dst);
  while (len > 0) {
    const uint64_t sector_off = offset & ~uint64_t(2047);
    const size_t within = size_t(offset - sector_off);
    const size_t take = std::min(len, 2048 - within);
    auto it = g_sectors.find(sector_off);
    if (it == g_sectors.end()) {
      std::memset(out, 0, take);
    } else {
      std::memcpy(out, it->second.data() + within, take);
    }
    out += take;
    offset += take;
    len -= take;
  }
  return true;
}

std::vector<uint8_t> Pattern(size_t n, uint8_t seed) {
  std::vector<uint8_t> v(n);
  for (size_t i = 0; i < n; ++i) v[i] = uint8_t(seed + i * 31);
  return v;
}

void PutFile(uint64_t base, uint32_t sector, const std::vector<uint8_t>& data) {
  for (size_t done = 0; done < data.size(); done += 2048) {
    const size_t take = std::min(size_t(2048), data.size() - done);
    PutSector(base + uint64_t(sector) * 2048 + done,
              std::vector<uint8_t>(data.begin() + done, data.begin() + done + take));
  }
}

struct Spec {
  std::string name;
  uint32_t sector;
  uint32_t size;
  bool is_dir;
};
std::vector<uint8_t> DirTable(const std::vector<Spec>& specs) {
  std::vector<uint8_t> t;
  std::vector<size_t> starts;
  for (const Spec& s : specs) {
    starts.push_back(t.size());
    auto p16 = [&](uint16_t x) { t.push_back(uint8_t(x)); t.push_back(uint8_t(x >> 8)); };
    auto p32 = [&](uint32_t x) {
      for (int i = 0; i < 4; ++i) t.push_back(uint8_t(x >> (8 * i)));
    };
    p16(0xFFFF);  // esquerdo: nenhum
    p16(0);       // direito: preenchido depois
    p32(s.sector);
    p32(s.size);
    t.push_back(s.is_dir ? 0x10 : 0x00);
    t.push_back(uint8_t(s.name.size()));
    t.insert(t.end(), s.name.begin(), s.name.end());
    while (t.size() % 4) t.push_back(0);
  }
  for (size_t i = 0; i + 1 < specs.size(); ++i) {
    const uint16_t right = uint16_t(starts[i + 1] / 4);
    t[starts[i] + 2] = uint8_t(right);
    t[starts[i] + 3] = uint8_t(right >> 8);
  }
  t[starts.back() + 2] = 0xFF;
  t[starts.back() + 3] = 0xFF;
  return t;
}

const std::vector<uint8_t> kXex = Pattern(5000, 7);
const std::vector<uint8_t> kDll = Pattern(1234, 99);
const std::vector<uint8_t> kNested = Pattern(300, 3);
const std::vector<uint8_t> kData = Pattern(999, 55);

// Monta a imagem sintética com a partição de jogo em `base` e devolve o
// tamanho de arquivo plausível (base + partição).
uint64_t BuildImage(uint64_t base) {
  g_sectors.clear();
  const auto sub_table = DirTable({{"mod.xex", 0x50, uint32_t(kNested.size()), false}});
  const auto root_table = DirTable({
      {"default.xex", 0x30, uint32_t(kXex.size()), false},
      {"CryENGINE.dll", 0x40, uint32_t(kDll.size()), false},
      {"dados.bin", 0x60, uint32_t(kData.size()), false},
      {"sub", 0x22, uint32_t(sub_table.size()), true},
  });
  std::vector<uint8_t> desc(2048, 0);
  std::memcpy(desc.data(), xdvdfs::kMagic, 20);
  std::memcpy(desc.data() + 0x7EC, xdvdfs::kMagic, 20);  // magic repetido no fim
  auto d32 = [&](size_t pos, uint32_t x) {
    for (int i = 0; i < 4; ++i) desc[pos + i] = uint8_t(x >> (8 * i));
  };
  d32(20, 0x21);
  d32(24, uint32_t(root_table.size()));
  PutSector(base + 0x20 * 2048, desc);
  PutSector(base + 0x21 * 2048, root_table);
  PutSector(base + 0x22 * 2048, sub_table);
  PutFile(base, 0x30, kXex);
  PutFile(base, 0x40, kDll);
  PutFile(base, 0x50, kNested);
  PutFile(base, 0x60, kData);
  return base + 0x70 * 2048;
}

std::string ShaOf(const std::vector<uint8_t>& v) {
  xdvdfs::Sha256 sha;
  sha.Update(v.data(), v.size());
  return sha.HexDigest();
}

// Abre a variante, confere base/enumeração e extração byte a byte (hash).
void TestVariant(const char* rotulo, uint64_t base) {
  const uint64_t file_size = BuildImage(base);
  std::vector<std::string> diag;
  xdvdfs::Volume vol;
  std::string error;
  const bool ok = xdvdfs::OpenVolume(
      Reader, file_size, vol, error,
      [&](const std::string& line) { diag.push_back(line); });
  std::printf("== %s (base 0x%llX) ==\n", rotulo, (unsigned long long)base);
  for (const auto& line : diag) std::printf("  %s\n", line.c_str());
  assert(ok);
  assert(vol.base == base);
  assert(xdvdfs::HasDefaultXex(vol));
  // O diagnóstico tem de nomear o descritor aceito no offset certo.
  char want[64];
  std::snprintf(want, sizeof(want), "descritor aceito em 0x%llX",
                (unsigned long long)(base + 0x10000));
  bool named = false;
  for (const auto& line : diag)
    if (line.find(want) != std::string::npos) named = true;
  assert(named);

  const std::map<std::string, std::vector<uint8_t>> expected{
      {"default.xex", kXex}, {"CryENGINE.dll", kDll}, {"sub/mod.xex", kNested}};
  int executables = 0;
  for (const auto& e : vol.entries) {
    if (e.is_dir || !xdvdfs::IsExecutable(e.path)) continue;
    ++executables;
    std::vector<uint8_t> got(e.size);
    assert(Reader(vol.base + uint64_t(e.sector) * 2048, got.data(), got.size()));
    assert(got == expected.at(e.path));          // byte a byte
    assert(ShaOf(got) == ShaOf(expected.at(e.path)));
  }
  assert(executables == 3);
  std::printf("  OK: %zu entradas, 3 executáveis byte a byte\n", vol.entries.size());
}

}  // namespace

int main() {
  // SHA-256 conhecido: "abc" e vazio.
  assert(ShaOf({'a', 'b', 'c'}) ==
         "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  assert(ShaOf({}) ==
         "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

  TestVariant("XGD2 (regressão: descritor em 0xFDA0000)", 0xFD90000ull);
  TestVariant("XGD3", 0x2080000ull);
  TestVariant("GDFX/XISO puro", 0ull);
  TestVariant("XGD1", 0x18300000ull);
  TestVariant("XGD2 híbrido", 0x89D80000ull);
  TestVariant("base desconhecida (varredura)", 0x4000000ull);

  // ZIP store byte a byte a partir da variante XGD2.
  {
    const uint64_t file_size = BuildImage(0xFD90000ull);
    xdvdfs::Volume vol;
    std::string error;
    assert(xdvdfs::OpenVolume(Reader, file_size, vol, error));
    std::vector<uint8_t> zip;
    xdvdfs::ZipStoreWriter writer([&](const void* d, size_t n) {
      const auto* p = static_cast<const uint8_t*>(d);
      zip.insert(zip.end(), p, p + n);
      return true;
    });
    auto patch = [&](uint64_t pos, uint32_t crc) {
      for (int i = 0; i < 4; ++i) zip[size_t(pos) + i] = uint8_t(crc >> (8 * i));
      return true;
    };
    for (const auto& e : vol.entries) {
      if (e.is_dir || !xdvdfs::IsExecutable(e.path)) continue;
      assert(writer.BeginFile(e.path, e.size));
      std::vector<uint8_t> buf(e.size);
      assert(Reader(vol.base + uint64_t(e.sector) * 2048, buf.data(), buf.size()));
      assert(writer.WriteChunk(buf.data(), buf.size()));
      assert(writer.EndFile(patch));
    }
    assert(writer.Finish());
    FILE* f = std::fopen("/tmp/xdvdfs-host-test.zip", "wb");
    assert(f);
    std::fwrite(zip.data(), 1, zip.size(), f);
    std::fclose(f);
    std::printf("ZIP sintético: %zu bytes em /tmp/xdvdfs-host-test.zip\n", zip.size());
  }

  // ISO inválida: erro em PT-BR, diagnóstico com offsets provados, sem crash.
  {
    g_sectors.clear();
    std::vector<std::string> diag;
    xdvdfs::Volume bad;
    std::string error;
    assert(!xdvdfs::OpenVolume(Reader, 7838695424ull, bad, error,
                               [&](const std::string& l) { diag.push_back(l); }));
    for (const auto& line : diag) std::printf("  %s\n", line.c_str());
    assert(diag.size() >= 6);  // tamanho + 5 bases + varredura
    std::printf("erro esperado: %s\n", error.c_str());
  }
  std::printf("HOST TEST OK\n");
  return 0;
}
