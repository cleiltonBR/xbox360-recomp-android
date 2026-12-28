// Teste de host do parser XDVDFS + ZIP + SHA-256 com imagem sintética.
// Nenhum dado de jogo real: construímos uma partição XGD2 falsa em memória
// (base 0xFDA0000 esparsa via mapa de setores) e provamos enumeração e
// extração byte a byte. Compilar: g++ -std=c++17 -I src tests/host_test.cpp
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

// Monta uma tabela de diretório (lista ligada pela direita) e devolve bytes.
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
  const uint16_t last = 0xFFFF;
  t[starts.back() + 2] = uint8_t(last);
  t[starts.back() + 3] = uint8_t(last >> 8);
  return t;
}

}  // namespace

int main() {
  // SHA-256 conhecido: "abc".
  {
    xdvdfs::Sha256 sha;
    sha.Update(reinterpret_cast<const uint8_t*>("abc"), 3);
    assert(sha.HexDigest() ==
           "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    xdvdfs::Sha256 empty;
    assert(empty.HexDigest() ==
           "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  }

  const uint64_t base = 0xFDA0000ull;  // XGD2
  const auto xex = Pattern(5000, 7);
  const auto dll = Pattern(1234, 99);
  const auto nested = Pattern(300, 3);
  const auto data = Pattern(999, 55);

  // Setores (relativos à partição): 0x21 tabela raiz, 0x22 tabela sub,
  // 0x30 default.xex, 0x40 CryENGINE.dll, 0x50 sub/mod.xex, 0x60 dados.bin
  const auto sub_table = DirTable({{"mod.xex", 0x50, uint32_t(nested.size()), false}});
  const auto root_table = DirTable({
      {"default.xex", 0x30, uint32_t(xex.size()), false},
      {"CryENGINE.dll", 0x40, uint32_t(dll.size()), false},
      {"dados.bin", 0x60, uint32_t(data.size()), false},
      {"sub", 0x22, uint32_t(sub_table.size()), true},
  });
  std::vector<uint8_t> desc(2048, 0);
  std::memcpy(desc.data(), xdvdfs::kMagic, 20);
  auto d32 = [&](size_t pos, uint32_t x) {
    for (int i = 0; i < 4; ++i) desc[pos + i] = uint8_t(x >> (8 * i));
  };
  d32(20, 0x21);
  d32(24, uint32_t(root_table.size()));
  PutSector(base + 0x20 * 2048, desc);
  PutSector(base + 0x21 * 2048, root_table);
  PutSector(base + 0x22 * 2048, sub_table);
  PutFile(base, 0x30, xex);
  PutFile(base, 0x40, dll);
  PutFile(base, 0x50, nested);
  PutFile(base, 0x60, data);

  xdvdfs::Volume vol;
  std::string error;
  assert(xdvdfs::OpenVolume(Reader, vol, error));
  assert(vol.base == base);
  assert(xdvdfs::HasDefaultXex(vol));
  int executables = 0;
  for (const auto& e : vol.entries) {
    std::printf("entrada: %s setor=%u tamanho=%u pasta=%d\n", e.path.c_str(), e.sector,
                e.size, int(e.is_dir));
    if (!e.is_dir && xdvdfs::IsExecutable(e.path)) ++executables;
  }
  assert(executables == 3);  // default.xex, CryENGINE.dll, sub/mod.xex

  // Extração para ZIP em memória, conferindo byte a byte.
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
  std::map<std::string, std::vector<uint8_t>> expected{
      {"default.xex", xex}, {"CryENGINE.dll", dll}, {"sub/mod.xex", nested}};
  for (const auto& e : vol.entries) {
    if (e.is_dir || !xdvdfs::IsExecutable(e.path)) continue;
    assert(writer.BeginFile(e.path, e.size));
    std::vector<uint8_t> buf(1024);
    uint32_t done = 0;
    xdvdfs::Sha256 sha;
    while (done < e.size) {
      const size_t take = std::min<size_t>(buf.size(), e.size - done);
      assert(Reader(vol.base + uint64_t(e.sector) * 2048 + done, buf.data(), take));
      sha.Update(buf.data(), take);
      assert(writer.WriteChunk(buf.data(), take));
      done += uint32_t(take);
    }
    assert(writer.EndFile(patch));
    xdvdfs::Sha256 want;
    want.Update(expected[e.path].data(), expected[e.path].size());
    assert(sha.HexDigest() == want.HexDigest());
  }
  assert(writer.Finish());
  FILE* f = std::fopen("/tmp/xdvdfs-host-test.zip", "wb");
  assert(f);
  std::fwrite(zip.data(), 1, zip.size(), f);
  std::fclose(f);
  std::printf("ZIP sintético: %zu bytes em /tmp/xdvdfs-host-test.zip\n", zip.size());

  // ISO inválida: erro em PT-BR, sem crash.
  g_sectors.clear();
  xdvdfs::Volume bad;
  assert(!xdvdfs::OpenVolume(Reader, bad, error));
  std::printf("erro esperado: %s\n", error.c_str());
  std::printf("HOST TEST OK\n");
  return 0;
}
