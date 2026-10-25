// SysY (Lv1 subset) -> Koopa IR / RISC-V assembly
//
// Usage: compiler <mode> <input> -o <output>
//   -koopa : SysY -> Koopa IR
//   -riscv : SysY -> RISC-V assembly
//
// Lv1 covers programs of the shape:
//   int main() { return <integer-literal>; }
// with // and /* */ comments, decimal / octal / hexadecimal literals.

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

struct CompileError : std::runtime_error {
  explicit CompileError(const std::string &msg) : std::runtime_error(msg) {}
};

enum class Tok {
  Int,
  Return,
  Ident,
  Num,
  LParen,
  RParen,
  LBrace,
  RBrace,
  Semi,
  End,
};

struct Token {
  Tok kind;
  long long num;
  std::string text;
  int line;
};

// ---------------------------------------------------------------- lexer ---

class Lexer {
 public:
  explicit Lexer(const std::string &src) : src_(src) {}

  std::vector<Token> Run() {
    std::vector<Token> out;
    for (;;) {
      SkipTrivia();
      if (pos_ >= src_.size()) {
        out.push_back(Token{Tok::End, 0, "", line_});
        return out;
      }
      const char c = src_[pos_];
      if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
        std::string id;
        while (pos_ < src_.size() &&
               (std::isalnum(static_cast<unsigned char>(src_[pos_])) ||
                src_[pos_] == '_')) {
          id.push_back(src_[pos_++]);
        }
        if (id == "int") {
          out.push_back(Token{Tok::Int, 0, id, line_});
        } else if (id == "return") {
          out.push_back(Token{Tok::Return, 0, id, line_});
        } else {
          out.push_back(Token{Tok::Ident, 0, id, line_});
        }
      } else if (std::isdigit(static_cast<unsigned char>(c))) {
        out.push_back(Token{Tok::Num, ReadNumber(), "", line_});
      } else {
        switch (c) {
          case '(':
            out.push_back(Token{Tok::LParen, 0, "(", line_});
            break;
          case ')':
            out.push_back(Token{Tok::RParen, 0, ")", line_});
            break;
          case '{':
            out.push_back(Token{Tok::LBrace, 0, "{", line_});
            break;
          case '}':
            out.push_back(Token{Tok::RBrace, 0, "}", line_});
            break;
          case ';':
            out.push_back(Token{Tok::Semi, 0, ";", line_});
            break;
          default:
            throw CompileError(std::string("unexpected character '") + c +
                               "' at line " + std::to_string(line_));
        }
        ++pos_;
      }
    }
  }

 private:
  void SkipTrivia() {
    for (;;) {
      while (pos_ < src_.size() &&
             std::isspace(static_cast<unsigned char>(src_[pos_]))) {
        if (src_[pos_] == '\n') ++line_;
        ++pos_;
      }
      if (pos_ + 1 < src_.size() && src_[pos_] == '/' && src_[pos_ + 1] == '/') {
        while (pos_ < src_.size() && src_[pos_] != '\n') ++pos_;
        continue;
      }
      if (pos_ + 1 < src_.size() && src_[pos_] == '/' && src_[pos_ + 1] == '*') {
        const int start_line = line_;
        pos_ += 2;
        for (;;) {
          if (pos_ + 1 >= src_.size()) {
            throw CompileError("unterminated block comment starting at line " +
                               std::to_string(start_line));
          }
          if (src_[pos_] == '*' && src_[pos_ + 1] == '/') {
            pos_ += 2;
            break;
          }
          if (src_[pos_] == '\n') ++line_;
          ++pos_;
        }
        continue;
      }
      return;
    }
  }

  long long ReadNumber() {
    unsigned long long value = 0;
    const int start = line_;
    if (src_[pos_] == '0' && pos_ + 1 < src_.size() &&
        (src_[pos_ + 1] == 'x' || src_[pos_ + 1] == 'X')) {
      pos_ += 2;
      const std::size_t begin = pos_;
      while (pos_ < src_.size() && std::isxdigit(static_cast<unsigned char>(src_[pos_]))) {
        const char d = src_[pos_++];
        value = value * 16 + static_cast<unsigned long long>(
                                 std::isdigit(static_cast<unsigned char>(d))
                                     ? d - '0'
                                     : std::tolower(static_cast<unsigned char>(d)) - 'a' + 10);
      }
      if (pos_ == begin) {
        throw CompileError("malformed hexadecimal literal at line " +
                           std::to_string(start));
      }
    } else if (src_[pos_] == '0' && pos_ + 1 < src_.size() &&
               std::isdigit(static_cast<unsigned char>(src_[pos_ + 1]))) {
      ++pos_;  // leading '0'
      while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
        const char d = src_[pos_++];
        if (d > '7') {
          throw CompileError("invalid digit in octal literal at line " +
                             std::to_string(start));
        }
        value = value * 8 + static_cast<unsigned long long>(d - '0');
      }
    } else {
      while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
        value = value * 10 + static_cast<unsigned long long>(src_[pos_++] - '0');
      }
    }
    return static_cast<long long>(static_cast<int32_t>(value));
  }

  const std::string &src_;
  std::size_t pos_ = 0;
  int line_ = 1;
};

// --------------------------------------------------------------- parser ---

// Parses the Lv1 program and returns the constant returned by main().
int32_t ParseProgram(const std::vector<Token> &toks) {
  std::size_t i = 0;
  auto fail = [&](const std::string &what) -> void {
    const Token &t = toks[std::min(i, toks.size() - 1)];
    throw CompileError(what + " at line " + std::to_string(t.line));
  };
  auto accept = [&](Tok k) -> bool {
    if (toks[i].kind == k) {
      ++i;
      return true;
    }
    return false;
  };
  auto expect = [&](Tok k, const char *what) -> void {
    if (!accept(k)) fail(std::string("expected ") + what);
  };

  expect(Tok::Int, "'int'");
  if (toks[i].kind != Tok::Ident) fail("expected function name");
  const std::string fn_name = toks[i].text;
  ++i;
  expect(Tok::LParen, "'('");
  if (toks[i].kind == Tok::Ident && toks[i].text == "void") ++i;
  expect(Tok::RParen, "')'");
  expect(Tok::LBrace, "'{'");
  expect(Tok::Return, "'return'");
  if (toks[i].kind != Tok::Num) fail("expected an integer literal");
  const int32_t value = static_cast<int32_t>(toks[i].num);
  ++i;
  expect(Tok::Semi, "';'");
  expect(Tok::RBrace, "'}'");

  if (fn_name != "main") {
    throw CompileError("Lv1 only supports the 'main' function, found '" + fn_name + "'");
  }
  return value;
}

// --------------------------------------------------------------- emitters ---

std::string EmitKoopa(int32_t value) {
  std::ostringstream os;
  os << "fun @main(): i32 {\n";
  os << "%entry:\n";
  os << "  ret " << value << "\n";
  os << "}\n";
  return os.str();
}

std::string EmitRiscv(int32_t value) {
  std::ostringstream os;
  os << "  .text\n";
  os << "  .globl main\n";
  os << "main:\n";
  os << "  li a0, " << value << "\n";
  os << "  ret\n";
  return os.str();
}

// ------------------------------------------------------------------ main ---

std::string ReadFile(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw CompileError("cannot open input file: " + path);
  std::ostringstream ss;
  ss << in.rdbuf();
  std::string src = ss.str();
  if (src.size() >= 3 && static_cast<unsigned char>(src[0]) == 0xEF &&
      static_cast<unsigned char>(src[1]) == 0xBB &&
      static_cast<unsigned char>(src[2]) == 0xBF) {
    src.erase(0, 3);  // strip UTF-8 BOM
  }
  return src;
}

void WriteFile(const std::string &path, const std::string &content) {
  std::ofstream out(path, std::ios::binary);
  if (!out) throw CompileError("cannot open output file: " + path);
  out << content;
  if (!out) throw CompileError("failed writing output file: " + path);
}

}  // namespace

int main(int argc, char **argv) {
  std::string mode;
  std::string input;
  std::string output;
  bool have_output = false;

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "-o") {
      if (i + 1 >= argc) {
        std::cerr << "error: missing argument after '-o'\n";
        return 1;
      }
      output = argv[++i];
      have_output = true;
    } else if (arg == "-koopa" || arg == "-riscv" || arg == "-perf") {
      mode = arg;
    } else if (!arg.empty() && arg[0] == '-') {
      std::cerr << "error: unknown option '" << arg << "'\n";
      return 1;
    } else if (input.empty()) {
      input = arg;
    } else {
      std::cerr << "error: unexpected argument '" << arg << "'\n";
      return 1;
    }
  }

  if (mode.empty() || input.empty()) {
    std::cerr << "usage: compiler <mode> <input> -o <output>\n"
              << "  modes: -koopa, -riscv\n";
    return 1;
  }
  if (!have_output) output = "-";

  try {
    const std::string src = ReadFile(input);
    Lexer lexer(src);
    const std::vector<Token> toks = lexer.Run();
    const int32_t value = ParseProgram(toks);
    const std::string text = (mode == "-koopa") ? EmitKoopa(value) : EmitRiscv(value);
    if (output == "-") {
      std::cout << text;
    } else {
      WriteFile(output, text);
    }
  } catch (const CompileError &e) {
    std::cerr << "error: " << e.what() << "\n";
    return 1;
  }
  return 0;
}
