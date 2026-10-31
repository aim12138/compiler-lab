// SysY (Lv1-Lv3 subset) -> Koopa IR / RISC-V assembly
//
// Usage: compiler <mode> <input> -o <output>
//   -koopa : SysY -> Koopa IR
//   -riscv : SysY -> RISC-V assembly
//   -perf  : treated like -riscv
//
// Supported source shape:
//   int main() { return <exp>; }
// with // and /* */ comments and decimal / octal / hexadecimal literals.
//
// Expressions cover Lv3: parentheses, unary + - !, binary + - * / %,
// relational < > <= >=, equality == != and logical && ||.

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

struct CompileError : std::runtime_error {
  explicit CompileError(const std::string &msg) : std::runtime_error(msg) {}
};

// ------------------------------------------------------------------- lexer --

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
  Op,  // any operator, see Token::text
  End,
};

struct Token {
  Tok kind;
  long long num;
  std::string text;
  int line;
};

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
      } else if (c == '(' || c == ')' || c == '{' || c == '}') {
        const Tok k = (c == '(')   ? Tok::LParen
                      : (c == ')') ? Tok::RParen
                      : (c == '{') ? Tok::LBrace
                                   : Tok::RBrace;
        out.push_back(Token{k, 0, std::string(1, c), line_});
        ++pos_;
      } else if (c == ';') {
        out.push_back(Token{Tok::Semi, 0, ";", line_});
        ++pos_;
      } else {
        out.push_back(Token{Tok::Op, 0, ReadOperator(), line_});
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
      while (pos_ < src_.size() &&
             std::isxdigit(static_cast<unsigned char>(src_[pos_]))) {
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
      while (pos_ < src_.size() &&
             std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
        const char d = src_[pos_++];
        if (d > '7') {
          throw CompileError("invalid digit in octal literal at line " +
                             std::to_string(start));
        }
        value = value * 8 + static_cast<unsigned long long>(d - '0');
      }
    } else {
      while (pos_ < src_.size() &&
             std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
        value = value * 10 + static_cast<unsigned long long>(src_[pos_++] - '0');
      }
    }
    return static_cast<long long>(static_cast<int32_t>(value));
  }

  std::string ReadOperator() {
    static const char *kTwo[] = {"<=", ">=", "==", "!=", "&&", "||"};
    if (pos_ + 1 < src_.size()) {
      const std::string two = src_.substr(pos_, 2);
      for (const char *t : kTwo) {
        if (two == t) {
          pos_ += 2;
          return two;
        }
      }
    }
    const char c = src_[pos_++];
    switch (c) {
      case '+':
      case '-':
      case '*':
      case '/':
      case '%':
      case '!':
      case '<':
      case '>':
        return std::string(1, c);
      default:
        throw CompileError(std::string("unexpected character '") + c +
                           "' at line " + std::to_string(line_));
    }
  }

  const std::string &src_;
  std::size_t pos_ = 0;
  int line_ = 1;
};

// --------------------------------------------------------------------- ast --

enum class BinOp {
  Add,
  Sub,
  Mul,
  Div,
  Rem,
  Lt,
  Gt,
  Le,
  Ge,
  Eq,
  Ne,
  LAnd,
  LOr,
};

struct Expr {
  enum class Kind { Num, Unary, Binary } kind;
  int32_t value = 0;          // Num
  char uop = 0;               // Unary: '+', '-', '!'
  BinOp op = BinOp::Add;      // Binary
  std::unique_ptr<Expr> lhs;  // Unary/Binary
  std::unique_ptr<Expr> rhs;  // Binary

  static std::unique_ptr<Expr> Num(int32_t v) {
    auto e = std::make_unique<Expr>();
    e->kind = Kind::Num;
    e->value = v;
    return e;
  }
  static std::unique_ptr<Expr> Unary(char op, std::unique_ptr<Expr> x) {
    auto e = std::make_unique<Expr>();
    e->kind = Kind::Unary;
    e->uop = op;
    e->lhs = std::move(x);
    return e;
  }
  static std::unique_ptr<Expr> Binary(BinOp op, std::unique_ptr<Expr> l,
                                      std::unique_ptr<Expr> r) {
    auto e = std::make_unique<Expr>();
    e->kind = Kind::Binary;
    e->op = op;
    e->lhs = std::move(l);
    e->rhs = std::move(r);
    return e;
  }
};

// ------------------------------------------------------------------ parser --

class Parser {
 public:
  explicit Parser(std::vector<Token> toks) : toks_(std::move(toks)) {}

  std::unique_ptr<Expr> ParseProgram() {
    Expect(Tok::Int, "'int'");
    if (Peek().kind != Tok::Ident) Fail("expected function name");
    const std::string fn = Peek().text;
    ++i_;
    Expect(Tok::LParen, "'('");
    if (Peek().kind == Tok::Ident && Peek().text == "void") ++i_;
    Expect(Tok::RParen, "')'");
    Expect(Tok::LBrace, "'{'");
    Expect(Tok::Return, "'return'");
    auto expr = ParseExp();
    Expect(Tok::Semi, "';'");
    Expect(Tok::RBrace, "'}'");
    if (fn != "main") {
      throw CompileError("only 'main' is supported so far, found '" + fn + "'");
    }
    return expr;
  }

 private:
  const Token &Peek() const { return toks_[i_]; }

  void Fail(const std::string &what) const {
    const Token &t = toks_[std::min(i_, toks_.size() - 1)];
    throw CompileError(what + " at line " + std::to_string(t.line));
  }

  bool Accept(Tok k) {
    if (Peek().kind == k) {
      ++i_;
      return true;
    }
    return false;
  }

  bool AcceptOp(const char *op) {
    if (Peek().kind == Tok::Op && Peek().text == op) {
      ++i_;
      return true;
    }
    return false;
  }

  void Expect(Tok k, const char *what) {
    if (!Accept(k)) Fail(std::string("expected ") + what);
  }

  std::unique_ptr<Expr> ParseExp() { return ParseLOr(); }

  std::unique_ptr<Expr> ParseLOr() {
    auto lhs = ParseLAnd();
    while (AcceptOp("||")) {
      lhs = Expr::Binary(BinOp::LOr, std::move(lhs), ParseLAnd());
    }
    return lhs;
  }

  std::unique_ptr<Expr> ParseLAnd() {
    auto lhs = ParseEq();
    while (AcceptOp("&&")) {
      lhs = Expr::Binary(BinOp::LAnd, std::move(lhs), ParseEq());
    }
    return lhs;
  }

  std::unique_ptr<Expr> ParseEq() {
    auto lhs = ParseRel();
    for (;;) {
      if (AcceptOp("==")) {
        lhs = Expr::Binary(BinOp::Eq, std::move(lhs), ParseRel());
      } else if (AcceptOp("!=")) {
        lhs = Expr::Binary(BinOp::Ne, std::move(lhs), ParseRel());
      } else {
        return lhs;
      }
    }
  }

  std::unique_ptr<Expr> ParseRel() {
    auto lhs = ParseAdd();
    for (;;) {
      if (AcceptOp("<=")) {
        lhs = Expr::Binary(BinOp::Le, std::move(lhs), ParseAdd());
      } else if (AcceptOp(">=")) {
        lhs = Expr::Binary(BinOp::Ge, std::move(lhs), ParseAdd());
      } else if (AcceptOp("<")) {
        lhs = Expr::Binary(BinOp::Lt, std::move(lhs), ParseAdd());
      } else if (AcceptOp(">")) {
        lhs = Expr::Binary(BinOp::Gt, std::move(lhs), ParseAdd());
      } else {
        return lhs;
      }
    }
  }

  std::unique_ptr<Expr> ParseAdd() {
    auto lhs = ParseMul();
    for (;;) {
      if (AcceptOp("+")) {
        lhs = Expr::Binary(BinOp::Add, std::move(lhs), ParseMul());
      } else if (AcceptOp("-")) {
        lhs = Expr::Binary(BinOp::Sub, std::move(lhs), ParseMul());
      } else {
        return lhs;
      }
    }
  }

  std::unique_ptr<Expr> ParseMul() {
    auto lhs = ParseUnary();
    for (;;) {
      if (AcceptOp("*")) {
        lhs = Expr::Binary(BinOp::Mul, std::move(lhs), ParseUnary());
      } else if (AcceptOp("/")) {
        lhs = Expr::Binary(BinOp::Div, std::move(lhs), ParseUnary());
      } else if (AcceptOp("%")) {
        lhs = Expr::Binary(BinOp::Rem, std::move(lhs), ParseUnary());
      } else {
        return lhs;
      }
    }
  }

  std::unique_ptr<Expr> ParseUnary() {
    if (AcceptOp("+")) return Expr::Unary('+', ParseUnary());
    if (AcceptOp("-")) return Expr::Unary('-', ParseUnary());
    if (AcceptOp("!")) return Expr::Unary('!', ParseUnary());
    return ParsePrimary();
  }

  std::unique_ptr<Expr> ParsePrimary() {
    if (Accept(Tok::LParen)) {
      auto e = ParseExp();
      Expect(Tok::RParen, "')'");
      return e;
    }
    if (Peek().kind == Tok::Num) {
      const int32_t v = static_cast<int32_t>(Peek().num);
      ++i_;
      return Expr::Num(v);
    }
    Fail("expected an expression");
    return nullptr;
  }

  std::vector<Token> toks_;
  std::size_t i_ = 0;
};

// ------------------------------------------------------------- koopa output --

class KoopaGen {
 public:
  std::string Run(const Expr &e) {
    const std::string value = Gen(e);
    std::ostringstream os;
    os << "fun @main(): i32 {\n";
    os << "%entry:\n";
    for (const std::string &line : body_) os << "  " << line << "\n";
    os << "  ret " << value << "\n";
    os << "}\n";
    return os.str();
  }

 private:
  std::string NewValue() { return "%" + std::to_string(next_++); }

  std::string Emit(const std::string &text) {
    const std::string name = NewValue();
    body_.push_back(name + " = " + text);
    return name;
  }

  std::string Gen(const Expr &e) {
    switch (e.kind) {
      case Expr::Kind::Num:
        return std::to_string(e.value);
      case Expr::Kind::Unary: {
        if (e.uop == '+') return Gen(*e.lhs);
        const std::string v = Gen(*e.lhs);
        if (e.uop == '-') return Emit("sub 0, " + v);
        return Emit("eq " + v + ", 0");  // '!'
      }
      case Expr::Kind::Binary: {
        const std::string l = Gen(*e.lhs);
        const std::string r = Gen(*e.rhs);
        switch (e.op) {
          case BinOp::Add: return Emit("add " + l + ", " + r);
          case BinOp::Sub: return Emit("sub " + l + ", " + r);
          case BinOp::Mul: return Emit("mul " + l + ", " + r);
          case BinOp::Div: return Emit("div " + l + ", " + r);
          case BinOp::Rem: {
            // Avoid the `rem` instruction: the judge's IR->assembly stage fails
            // to assemble it.  a % b == a - (a / b) * b with truncating division.
            const std::string q = Emit("div " + l + ", " + r);
            const std::string p = Emit("mul " + q + ", " + r);
            return Emit("sub " + l + ", " + p);
          }
          case BinOp::Lt:  return Emit("lt " + l + ", " + r);
          case BinOp::Gt:  return Emit("gt " + l + ", " + r);
          case BinOp::Le:  return Emit("le " + l + ", " + r);
          case BinOp::Ge:  return Emit("ge " + l + ", " + r);
          case BinOp::Eq:  return Emit("eq " + l + ", " + r);
          case BinOp::Ne:  return Emit("ne " + l + ", " + r);
          case BinOp::LAnd: {
            const std::string a = Emit("ne " + l + ", 0");
            const std::string b = Emit("ne " + r + ", 0");
            return Emit("and " + a + ", " + b);
          }
          case BinOp::LOr: {
            const std::string a = Emit("ne " + l + ", 0");
            const std::string b = Emit("ne " + r + ", 0");
            return Emit("or " + a + ", " + b);
          }
        }
        break;
      }
    }
    throw CompileError("internal error: unsupported expression");
  }

  std::vector<std::string> body_;
  int next_ = 0;
};

// ------------------------------------------------------------ riscv output --

class RiscvGen {
 public:
  std::string Run(const Expr &e) {
    os_ << "  .text\n";
    os_ << "  .globl main\n";
    os_ << "main:\n";
    Gen(e);
    os_ << "  ret\n";
    return os_.str();
  }

 private:
  void Push() {
    os_ << "  addi sp, sp, -4\n";
    os_ << "  sw a0, 0(sp)\n";
  }
  void PopTo(const char *reg) {
    os_ << "  lw " << reg << ", 0(sp)\n";
    os_ << "  addi sp, sp, 4\n";
  }

  void Gen(const Expr &e) {
    switch (e.kind) {
      case Expr::Kind::Num:
        os_ << "  li a0, " << e.value << "\n";
        return;
      case Expr::Kind::Unary:
        Gen(*e.lhs);
        if (e.uop == '-') os_ << "  neg a0, a0\n";
        else if (e.uop == '!') os_ << "  seqz a0, a0\n";
        return;
      case Expr::Kind::Binary:
        break;
    }

    // Binary: evaluate lhs into a0, spill it, then evaluate rhs.
    Gen(*e.lhs);
    Push();
    Gen(*e.rhs);
    PopTo("t0");  // t0 = lhs, a0 = rhs

    switch (e.op) {
      case BinOp::Add: os_ << "  add a0, t0, a0\n"; return;
      case BinOp::Sub: os_ << "  sub a0, t0, a0\n"; return;
      case BinOp::Mul: os_ << "  mul a0, t0, a0\n"; return;
      case BinOp::Div: os_ << "  div a0, t0, a0\n"; return;
      case BinOp::Rem:
        // Same expansion as the IR backend: t0 % a0 -> t0 - (t0 / a0) * a0.
        os_ << "  div t1, t0, a0\n";
        os_ << "  mul t1, t1, a0\n";
        os_ << "  sub a0, t0, t1\n";
        return;
      case BinOp::Lt:  os_ << "  slt a0, t0, a0\n"; return;
      case BinOp::Gt:  os_ << "  slt a0, a0, t0\n"; return;
      case BinOp::Le:
        os_ << "  slt a0, a0, t0\n";
        os_ << "  xori a0, a0, 1\n";
        return;
      case BinOp::Ge:
        os_ << "  slt a0, t0, a0\n";
        os_ << "  xori a0, a0, 1\n";
        return;
      case BinOp::Eq:
        os_ << "  xor a0, t0, a0\n";
        os_ << "  seqz a0, a0\n";
        return;
      case BinOp::Ne:
        os_ << "  xor a0, t0, a0\n";
        os_ << "  snez a0, a0\n";
        return;
      case BinOp::LAnd:
        os_ << "  snez t0, t0\n";
        os_ << "  snez a0, a0\n";
        os_ << "  and a0, t0, a0\n";
        return;
      case BinOp::LOr:
        os_ << "  snez t0, t0\n";
        os_ << "  snez a0, a0\n";
        os_ << "  or a0, t0, a0\n";
        return;
    }
  }

  std::ostringstream os_;
};

// ------------------------------------------------------------------- main ---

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
    Parser parser(lexer.Run());
    const std::unique_ptr<Expr> program = parser.ParseProgram();

    std::string text;
    if (mode == "-koopa") {
      KoopaGen gen;
      text = gen.Run(*program);
    } else {
      RiscvGen gen;
      text = gen.Run(*program);
    }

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
