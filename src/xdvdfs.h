// Parser XDVDFS/GDFX próprio (somente leitura), ZIP store e SHA-256.
// Sem código de terceiros e sem dados de jogo: lê a imagem do dono por
// acesso aleatório (callback), enumera a árvore e extrai só executáveis.
//
// Formato (documentado e estável):
// - setor = 2048 bytes; descritor de volume no setor 0x20 da partição de
//   jogo: magic "MICROSOFT*XBOX*MEDIA" (20 bytes), setor da tabela raiz
//   (u32 LE em +20) e tamanho da tabela raiz (u32 LE em +24).
// - partição de jogo: XGD2 em 0xFDA0000, XGD3 em 0x2080000, imagem já
//   extraída (GDFX) em 0. Probamos os três e conferimos o magic.
// - tabela de diretório: árvore binária de entradas; cada entrada:
//   u16 filho esquerdo, u16 filho direito (deslocamentos em unidades de
//   4 bytes a partir do início da tabela; 0xFFFF = nenhum), u32 setor
//   inicial, u32 tamanho, u8 atributos (0x10 = pasta), u8 tamanho do
//   nome, nome, preenchimento até múltiplo de 4.

#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace xdvdfs {

inline constexpr uint64_t kSectorSize = 2048;
inline constexpr char kMagic[] = "MICROSOFT*XBOX*MEDIA";  // 20 bytes

// Lê exatamente `len` bytes em `offset`; false se não conseguiu.
using Reader = std::function<bool(uint64_t offset, void* dst, size_t len)>;

struct Entry {
  std::string path;      // caminho com '/', sem barra inicial
  uint32_t sector = 0;   // setor inicial (relativo à partição de jogo)
  uint32_t size = 0;
  bool is_dir = false;
};

struct Volume {
  uint64_t base = 0;  // deslocamento da partição de jogo na imagem
  std::vector<Entry> entries;
};

inline uint16_t Rd16(const uint8_t* p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
inline uint32_t Rd32(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) |
         (uint32_t(p[3]) << 24);
}

inline bool ReadExact(const Reader& read, uint64_t offset, std::vector<uint8_t>& out,
                      size_t len) {
  out.resize(len);
  return len == 0 || read(offset, out.data(), len);
}

inline bool ParseDirTable(const Reader& read, uint64_t base, uint32_t sector, uint32_t size,
                          const std::string& prefix, std::vector<Entry>& out,
                          std::string& error, int depth) {
  if (depth > 16) {
    error = "pastas fundas demais na imagem (possível ISO corrompida)";
    return false;
  }
  if (size == 0 || size > 64u * 1024 * 1024) {
    error = "tabela de diretório com tamanho inválido";
    return false;
  }
  std::vector<uint8_t> table;
  if (!ReadExact(read, base + uint64_t(sector) * kSectorSize, table, size)) {
    error = "não consegui ler a tabela de arquivos da ISO";
    return false;
  }
  // Percorre a árvore binária com pilha e proteção contra ciclos.
  std::vector<uint32_t> stack{0};
  std::vector<bool> visited(table.size() / 4 + 1, false);
  std::vector<Entry> dirs;
  while (!stack.empty()) {
    const uint32_t off = stack.back();
    stack.pop_back();
    if (off == 0xFFFF) continue;
    const size_t pos = size_t(off) * 4;
    if (pos + 14 > table.size()) {
      error = "entrada de diretório fora da tabela (ISO corrompida?)";
      return false;
    }
    if (visited[off]) continue;
    visited[off] = true;
    const uint8_t* e = table.data() + pos;
    const uint16_t left = Rd16(e);
    const uint16_t right = Rd16(e + 2);
    if (left == 0xFFFF && right == 0xFFFF && Rd32(e + 4) == 0 && Rd32(e + 8) == 0) {
      continue;  // preenchimento 0xFF no fim do setor
    }
    Entry entry;
    entry.sector = Rd32(e + 4);
    entry.size = Rd32(e + 8);
    entry.is_dir = (e[12] & 0x10) != 0;
    const uint8_t name_len = e[13];
    if (pos + 14 + name_len > table.size() || name_len == 0) {
      error = "nome de arquivo inválido na tabela (ISO corrompida?)";
      return false;
    }
    const std::string name(reinterpret_cast<const char*>(e + 14), name_len);
    entry.path = prefix.empty() ? name : prefix + "/" + name;
    if (entry.is_dir) {
      dirs.push_back(entry);
    } else {
      out.push_back(entry);
    }
    if (left != 0xFFFF) stack.push_back(left);
    if (right != 0xFFFF) stack.push_back(right);
  }
  for (const Entry& dir : dirs) {
    out.push_back(dir);
    if (dir.size > 0 &&
        !ParseDirTable(read, base, dir.sector, dir.size, dir.path, out, error, depth + 1)) {
      return false;
    }
  }
  return true;
}

// Abre o volume: prova as bases conhecidas e enumera tudo.
inline bool OpenVolume(const Reader& read, Volume& volume, std::string& error) {
  static constexpr uint64_t kBases[] = {0xFDA0000ull, 0x2080000ull, 0ull, 0x18300000ull};
  for (uint64_t base : kBases) {
    std::vector<uint8_t> desc;
    if (!ReadExact(read, base + 0x20 * kSectorSize, desc, 0x800)) continue;
    if (std::memcmp(desc.data(), kMagic, 20) != 0) continue;
    const uint32_t root_sector = Rd32(desc.data() + 20);
    const uint32_t root_size = Rd32(desc.data() + 24);
    volume.base = base;
    volume.entries.clear();
    if (!ParseDirTable(read, base, root_sector, root_size, "", volume.entries, error, 0)) {
      return false;
    }
    return true;
  }
  error =
      "ISO não reconhecida como disco de Xbox 360 (sem descritor XDVDFS). "
      "Confira se escolheu a ISO do jogo, não um arquivo compactado.";
  return false;
}

inline bool IsExecutable(const std::string& path) {
  auto ends = [&](const char* suffix) {
    const size_t n = std::strlen(suffix);
    if (path.size() < n) return false;
    for (size_t i = 0; i < n; ++i) {
      char a = path[path.size() - n + i];
      if (a >= 'A' && a <= 'Z') a = char(a - 'A' + 'a');
      if (a != suffix[i]) return false;
    }
    return true;
  };
  return ends(".xex") || ends(".dll");
}

inline bool HasDefaultXex(const Volume& volume) {
  for (const Entry& e : volume.entries) {
    if (e.is_dir) continue;
    std::string lower = e.path;
    for (char& c : lower)
      if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    if (lower == "default.xex") return true;
  }
  return false;
}

// ---------------- SHA-256 (implementação própria, FIPS 180-4) ----------------
class Sha256 {
 public:
  Sha256() { Reset(); }
  void Reset() {
    h_ = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
          0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    buf_len_ = 0;
    total_ = 0;
  }
  void Update(const uint8_t* data, size_t len) {
    total_ += len;
    while (len > 0) {
      const size_t take = std::min(len, 64 - buf_len_);
      std::memcpy(buf_.data() + buf_len_, data, take);
      buf_len_ += take;
      data += take;
      len -= take;
      if (buf_len_ == 64) {
        Block(buf_.data());
        buf_len_ = 0;
      }
    }
  }
  std::string HexDigest() {
    const uint64_t bits = total_ * 8;
    uint8_t pad = 0x80;
    Update(&pad, 1);
    pad = 0;
    while (buf_len_ != 56) Update(&pad, 1);
    uint8_t len_bytes[8];
    for (int i = 0; i < 8; ++i) len_bytes[i] = uint8_t(bits >> (56 - 8 * i));
    // Sem contar no total_: escreve direto no buffer.
    std::memcpy(buf_.data() + 56, len_bytes, 8);
    Block(buf_.data());
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    for (uint32_t v : h_)
      for (int i = 28; i >= 0; i -= 4) out += kHex[(v >> i) & 0xF];
    return out;
  }

 private:
  static uint32_t RotR(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
  void Block(const uint8_t* p) {
    static constexpr uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
        0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe,
        0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f,
        0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
        0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
        0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
        0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
        0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
        0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
      w[i] = (uint32_t(p[4 * i]) << 24) | (uint32_t(p[4 * i + 1]) << 16) |
             (uint32_t(p[4 * i + 2]) << 8) | uint32_t(p[4 * i + 3]);
    for (int i = 16; i < 64; ++i) {
      const uint32_t s0 = RotR(w[i - 15], 7) ^ RotR(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = RotR(w[i - 2], 17) ^ RotR(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6],
             hh = h_[7];
    for (int i = 0; i < 64; ++i) {
      const uint32_t s1 = RotR(e, 6) ^ RotR(e, 11) ^ RotR(e, 25);
      const uint32_t ch = (e & f) ^ (~e & g);
      const uint32_t t1 = hh + s1 + ch + k[i] + w[i];
      const uint32_t s0 = RotR(a, 2) ^ RotR(a, 13) ^ RotR(a, 22);
      const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t t2 = s0 + maj;
      hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d;
    h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += hh;
  }
  std::array<uint32_t, 8> h_{};
  std::array<uint8_t, 64> buf_{};
  size_t buf_len_ = 0;
  uint64_t total_ = 0;
};

inline uint32_t Crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
  crc = ~crc;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

// ---------------- ZIP store (sem compressão) ----------------
// Escreve em fluxo: o chamador fornece o destino (arquivo) e alimenta cada
// arquivo em pedaços, sem carregar a ISO nem o executável inteiro na RAM.
class ZipStoreWriter {
 public:
  using Sink = std::function<bool(const void* data, size_t len)>;
  explicit ZipStoreWriter(Sink sink) : sink_(std::move(sink)) {}

  bool BeginFile(const std::string& name, uint32_t size) {
    if (size > 0xFFFFFFF0u) return false;  // sem ZIP64: executável não chega lá
    current_ = Central{name, size, 0, offset_};
    std::vector<uint8_t> h;
    Put32(h, 0x04034b50);
    Put16(h, 20);       // versão
    Put16(h, 0x0800);   // UTF-8
    Put16(h, 0);        // método store
    Put16(h, 0);        // hora
    Put16(h, 0x21);     // data 1980-01-01
    crc_pos_ = offset_ + h.size();
    Put32(h, 0);        // CRC (preenchido no fim via SeekBack, ou ver nota)
    Put32(h, size);
    Put32(h, size);
    Put16(h, uint16_t(name.size()));
    Put16(h, 0);
    h.insert(h.end(), name.begin(), name.end());
    return Write(h.data(), h.size());
  }

  bool WriteChunk(const uint8_t* data, size_t len) {
    current_.crc = Crc32Update(current_.crc, data, len);
    return Write(data, len);
  }

  // Fecha o arquivo atual. `patch_crc` regrava o CRC no cabeçalho local
  // (arquivo em disco permite; sem ele, o diretório central basta para a
  // maioria dos leitores, mas preferimos ZIP estritamente correto).
  bool EndFile(const std::function<bool(uint64_t, uint32_t)>& patch_crc) {
    if (patch_crc && !patch_crc(crc_pos_, current_.crc)) return false;
    central_.push_back(current_);
    return true;
  }

  bool Finish() {
    const uint64_t cd_start = offset_;
    for (const Central& c : central_) {
      std::vector<uint8_t> h;
      Put32(h, 0x02014b50);
      Put16(h, 20);
      Put16(h, 20);
      Put16(h, 0x0800);
      Put16(h, 0);
      Put16(h, 0);
      Put16(h, 0x21);
      Put32(h, c.crc);
      Put32(h, c.size);
      Put32(h, c.size);
      Put16(h, uint16_t(c.name.size()));
      Put16(h, 0);  // extra
      Put16(h, 0);  // comentário
      Put16(h, 0);  // disco
      Put16(h, 0);  // atributos internos
      Put32(h, 0);  // atributos externos
      Put32(h, uint32_t(c.local_offset));
      h.insert(h.end(), c.name.begin(), c.name.end());
      if (!Write(h.data(), h.size())) return false;
    }
    std::vector<uint8_t> end;
    Put32(end, 0x06054b50);
    Put16(end, 0);
    Put16(end, 0);
    Put16(end, uint16_t(central_.size()));
    Put16(end, uint16_t(central_.size()));
    Put32(end, uint32_t(offset_ - cd_start));
    Put32(end, uint32_t(cd_start));
    Put16(end, 0);
    return Write(end.data(), end.size());
  }

  uint64_t offset() const { return offset_; }

 private:
  struct Central {
    std::string name;
    uint32_t size = 0;
    uint32_t crc = 0;
    uint64_t local_offset = 0;
  };
  bool Write(const void* data, size_t len) {
    if (!sink_(data, len)) return false;
    offset_ += len;
    return true;
  }
  static void Put16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back(uint8_t(x));
    v.push_back(uint8_t(x >> 8));
  }
  static void Put32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(uint8_t(x));
    v.push_back(uint8_t(x >> 8));
    v.push_back(uint8_t(x >> 16));
    v.push_back(uint8_t(x >> 24));
  }
  Sink sink_;
  std::vector<Central> central_;
  Central current_;
  uint64_t offset_ = 0;
  uint64_t crc_pos_ = 0;
};

}  // namespace xdvdfs
