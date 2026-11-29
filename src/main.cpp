// SysY (Lv1-Lv8 subset) -> Koopa IR / RISC-V assembly
//
// Usage: compiler <mode> <input> -o <output>
//   -koopa : SysY -> Koopa IR
//   -riscv : SysY -> RISC-V assembly
//   -perf  : treated like -riscv
//
// Supported: main/functions (int/void), parameters, calls, recursion,
// global variables and constants, local variables, blocks and scoping,
// if/else, while/break/continue, and the full Lv3 expression set.

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

struct CompileError : std::runtime_error {
  explicit CompileError(const std::string &msg) : std::runtime_error(msg) {}
};

// ------------------------------------------------------------------- lexer --

enum class Tok {
  Int,
  Const,
  Return,
  If,
  Else,
  While,
  Break,
  Continue,
  Void,
  Ident,
  Num,
  LParen,
  RParen,
  LBrace,
  RBrace,
  Semi,
  Comma,
  Assign,
  Op,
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
        out.push_back(Token{KeywordKind(id), 0, id, line_});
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
      } else if (c == ',') {
        out.push_back(Token{Tok::Comma, 0, ",", line_});
        ++pos_;
      } else if (c == '=' && (pos_ + 1 >= src_.size() || src_[pos_ + 1] != '=')) {
        out.push_back(Token{Tok::Assign, 0, "=", line_});
        ++pos_;
      } else {
        out.push_back(Token{Tok::Op, 0, ReadOperator(), line_});
      }
    }
  }

 private:
  static Tok KeywordKind(const std::string &id) {
    if (id == "int") return Tok::Int;
    if (id == "const") return Tok::Const;
    if (id == "return") return Tok::Return;
    if (id == "if") return Tok::If;
    if (id == "else") return Tok::Else;
    if (id == "while") return Tok::While;
    if (id == "break") return Tok::Break;
    if (id == "continue") return Tok::Continue;
    if (id == "void") return Tok::Void;
    return Tok::Ident;
  }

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
      ++pos_;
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
  enum class Kind { Num, Var, Call, Unary, Binary } kind;
  int32_t value = 0;
  std::string name;
  char uop = 0;
  BinOp op = BinOp::Add;
  std::unique_ptr<Expr> lhs;
  std::unique_ptr<Expr> rhs;
  std::vector<std::unique_ptr<Expr>> args;

  static std::unique_ptr<Expr> Num(int32_t v) {
    auto e = std::make_unique<Expr>();
    e->kind = Kind::Num;
    e->value = v;
    return e;
  }
  static std::unique_ptr<Expr> Var(std::string n) {
    auto e = std::make_unique<Expr>();
    e->kind = Kind::Var;
    e->name = std::move(n);
    return e;
  }
  static std::unique_ptr<Expr> Call(std::string n) {
    auto e = std::make_unique<Expr>();
    e->kind = Kind::Call;
    e->name = std::move(n);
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

struct Block;

struct Stmt {
  enum class Kind { Decl, Assign, Return, ExprStmt, Block, If, While, Break, Continue } kind;
  bool is_const = false;
  std::string name;
  std::unique_ptr<Expr> expr;
  std::unique_ptr<Block> block;
  std::unique_ptr<Stmt> then_stmt;
  std::unique_ptr<Stmt> else_stmt;
  std::unique_ptr<Stmt> body_stmt;
};

struct Block {
  std::vector<Stmt> items;
};

struct FuncSig {
  bool is_void = false;
  int nparams = 0;
};

struct FuncDef {
  bool is_void = false;
  bool is_proto = false;
  std::string name;
  std::vector<std::string> params;
  std::unique_ptr<Block> body;
};

struct GlobalVar {
  bool is_const = false;
  std::string name;
  bool has_init = false;
  int32_t init = 0;
};

struct Program {
  std::vector<GlobalVar> globals;
  std::vector<FuncDef> funcs;
};

// ------------------------------------------------------------------ parser --

class Parser {
 public:
  explicit Parser(std::vector<Token> toks) : toks_(std::move(toks)) {}

  Program ParseProgram() {
    Program p;
    while (Peek().kind != Tok::End) {
      if (Peek().kind == Tok::Const ||
          (Peek().kind == Tok::Int && Peek(1).kind != Tok::Ident) ||
          (Peek().kind == Tok::Int && Peek(2).kind != Tok::LParen)) {
        ParseGlobalDecl(p);
      } else if (Peek().kind == Tok::Int || Peek().kind == Tok::Void) {
        p.funcs.push_back(ParseFuncDef());
      } else {
        Fail("expected a declaration or function definition");
      }
    }
    return p;
  }

 private:
  const Token &Peek(std::size_t k = 0) const {
    const std::size_t idx = std::min(i_ + k, toks_.size() - 1);
    return toks_[idx];
  }

  void Fail(const std::string &what) const {
    throw CompileError(what + " at line " + std::to_string(Peek().line));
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

  std::string ExpectIdent(const char *what) {
    if (Peek().kind != Tok::Ident) Fail(std::string("expected ") + what);
    return toks_[i_++].text;
  }

  void ParseGlobalDecl(Program &p) {
    const bool is_const = Accept(Tok::Const);
    Expect(Tok::Int, "'int'");
    for (;;) {
      GlobalVar g;
      g.is_const = is_const;
      g.name = ExpectIdent("identifier");
      if (is_const) {
        Expect(Tok::Assign, "'='");
        Expr const_expr = ParseExpTree();
        g.has_init = true;
        g.init = EvalGlobalConst(const_expr);
      } else if (Accept(Tok::Assign)) {
        Expr init_expr = ParseExpTree();
        g.has_init = true;
        g.init = EvalGlobalConst(init_expr);
      }
      if (g.is_const) global_consts_[g.name] = g.init;
      p.globals.push_back(g);
      if (!Accept(Tok::Comma)) break;
    }
    Expect(Tok::Semi, "';'");
  }

  // Parses an expression into a standalone tree (used for global initialisers,
  // where the caller takes ownership).
  Expr ParseExpTree() {
    std::unique_ptr<Expr> e = ParseExp();
    Expr copy;
    copy.kind = e->kind;
    copy.value = e->value;
    copy.name = e->name;
    copy.uop = e->uop;
    copy.op = e->op;
    copy.lhs = std::move(e->lhs);
    copy.rhs = std::move(e->rhs);
    copy.args = std::move(e->args);
    return copy;
  }

  int32_t EvalGlobalConst(const Expr &e) {
    switch (e.kind) {
      case Expr::Kind::Num:
        return e.value;
      case Expr::Kind::Var: {
        const auto f = global_consts_.find(e.name);
        if (f == global_consts_.end()) {
          throw CompileError("global initialiser must be constant: '" + e.name + "'");
        }
        return f->second;
      }
      case Expr::Kind::Unary: {
        const int32_t v = EvalGlobalConst(*e.lhs);
        if (e.uop == '+') return v;
        if (e.uop == '-') return static_cast<int32_t>(0u - static_cast<uint32_t>(v));
        return v == 0 ? 1 : 0;
      }
      case Expr::Kind::Binary: {
        const int32_t a = EvalGlobalConst(*e.lhs);
        const int32_t b = EvalGlobalConst(*e.rhs);
        switch (e.op) {
          case BinOp::Add: return static_cast<int32_t>(static_cast<uint32_t>(a) + static_cast<uint32_t>(b));
          case BinOp::Sub: return static_cast<int32_t>(static_cast<uint32_t>(a) - static_cast<uint32_t>(b));
          case BinOp::Mul: return static_cast<int32_t>(static_cast<uint32_t>(a) * static_cast<uint32_t>(b));
          case BinOp::Div: return b == 0 ? 0 : static_cast<int32_t>(static_cast<int64_t>(a) / b);
          case BinOp::Rem: return b == 0 ? 0 : static_cast<int32_t>(static_cast<int64_t>(a) % b);
          case BinOp::Lt: return a < b ? 1 : 0;
          case BinOp::Gt: return a > b ? 1 : 0;
          case BinOp::Le: return a <= b ? 1 : 0;
          case BinOp::Ge: return a >= b ? 1 : 0;
          case BinOp::Eq: return a == b ? 1 : 0;
          case BinOp::Ne: return a != b ? 1 : 0;
          case BinOp::LAnd: return (a != 0 && b != 0) ? 1 : 0;
          case BinOp::LOr: return (a != 0 || b != 0) ? 1 : 0;
        }
        break;
      }
      case Expr::Kind::Call:
        throw CompileError("global initialiser cannot contain a call");
    }
    throw CompileError("internal error: cannot evaluate global initialiser");
  }

  FuncDef ParseFuncDef() {
    FuncDef f;
    if (Accept(Tok::Void)) {
      f.is_void = true;
    } else {
      Expect(Tok::Int, "'int'");
    }
    f.name = ExpectIdent("function name");
    Expect(Tok::LParen, "'('");
    if (Peek().kind == Tok::Void && Peek(1).kind == Tok::RParen) {
      ++i_;
    } else if (Peek().kind != Tok::RParen) {
      for (;;) {
        Expect(Tok::Int, "'int'");
        f.params.push_back(ExpectIdent("parameter name"));
        if (!Accept(Tok::Comma)) break;
      }
    }
    Expect(Tok::RParen, "')'");
    if (Accept(Tok::Semi)) {
      f.is_proto = true;  // function prototype: signature only
      return f;
    }
    f.body = ParseBlock();
    return f;
  }

  std::unique_ptr<Block> ParseBlock() {
    Expect(Tok::LBrace, "'{'");
    auto b = std::make_unique<Block>();
    for (;;) {
      if (Accept(Tok::RBrace)) break;
      if (Peek().kind == Tok::End) Fail("unexpected end of input in block");
      if (Peek().kind == Tok::Const || Peek().kind == Tok::Int) {
        ParseDecl(*b);
      } else {
        b->items.push_back(ParseStmt());
      }
    }
    return b;
  }

  void ParseDecl(Block &b) {
    const bool is_const = Accept(Tok::Const);
    Expect(Tok::Int, "'int'");
    for (;;) {
      Stmt s;
      s.kind = Stmt::Kind::Decl;
      s.is_const = is_const;
      s.name = ExpectIdent("identifier");
      if (is_const) {
        Expect(Tok::Assign, "'='");
        s.expr = ParseExp();
      } else if (Accept(Tok::Assign)) {
        s.expr = ParseExp();
      }
      b.items.push_back(std::move(s));
      if (!Accept(Tok::Comma)) break;
    }
    Expect(Tok::Semi, "';'");
  }

  Stmt ParseStmt() {
    if (Peek().kind == Tok::If) {
      ++i_;
      Expect(Tok::LParen, "'('");
      Stmt s;
      s.kind = Stmt::Kind::If;
      s.expr = ParseExp();
      Expect(Tok::RParen, "')'");
      s.then_stmt = std::make_unique<Stmt>(ParseStmt());
      if (Peek().kind == Tok::Else) {
        ++i_;
        s.else_stmt = std::make_unique<Stmt>(ParseStmt());
      }
      return s;
    }
    if (Peek().kind == Tok::While) {
      ++i_;
      Expect(Tok::LParen, "'('");
      Stmt s;
      s.kind = Stmt::Kind::While;
      s.expr = ParseExp();
      Expect(Tok::RParen, "')'");
      s.body_stmt = std::make_unique<Stmt>(ParseStmt());
      return s;
    }
    if (Peek().kind == Tok::Break) {
      ++i_;
      Expect(Tok::Semi, "';'");
      Stmt s;
      s.kind = Stmt::Kind::Break;
      return s;
    }
    if (Peek().kind == Tok::Continue) {
      ++i_;
      Expect(Tok::Semi, "';'");
      Stmt s;
      s.kind = Stmt::Kind::Continue;
      return s;
    }
    if (Peek().kind == Tok::Return) {
      ++i_;
      Stmt s;
      s.kind = Stmt::Kind::Return;
      if (!Accept(Tok::Semi)) {
        s.expr = ParseExp();
        Expect(Tok::Semi, "';'");
      }
      return s;
    }
    if (Peek().kind == Tok::LBrace) {
      Stmt s;
      s.kind = Stmt::Kind::Block;
      s.block = ParseBlock();
      return s;
    }
    if (Accept(Tok::Semi)) {
      Stmt s;
      s.kind = Stmt::Kind::ExprStmt;
      return s;
    }
    if (Peek().kind == Tok::Ident && Peek(1).kind == Tok::Assign) {
      Stmt s;
      s.kind = Stmt::Kind::Assign;
      s.name = toks_[i_++].text;
      Expect(Tok::Assign, "'='");
      s.expr = ParseExp();
      Expect(Tok::Semi, "';'");
      return s;
    }
    Stmt s;
    s.kind = Stmt::Kind::ExprStmt;
    s.expr = ParseExp();
    Expect(Tok::Semi, "';'");
    return s;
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
    if (Peek().kind == Tok::Ident) {
      const std::string name = toks_[i_++].text;
      if (Accept(Tok::LParen)) {
        auto e = Expr::Call(name);
        if (Peek().kind != Tok::RParen) {
          for (;;) {
            e->args.push_back(ParseExp());
            if (!Accept(Tok::Comma)) break;
          }
        }
        Expect(Tok::RParen, "')'");
        return e;
      }
      return Expr::Var(name);
    }
    Fail("expected an expression");
    return nullptr;
  }

  std::vector<Token> toks_;
  std::size_t i_ = 0;
  std::map<std::string, int32_t> global_consts_;
};

// ------------------------------------------------------- constant helpers --

int32_t TruncDiv(int32_t a, int32_t b) {
  if (b == 0) return 0;
  return static_cast<int32_t>(static_cast<int64_t>(a) / static_cast<int64_t>(b));
}

int32_t TruncRem(int32_t a, int32_t b) {
  if (b == 0) return 0;
  return static_cast<int32_t>(static_cast<int64_t>(a) % static_cast<int64_t>(b));
}

// ------------------------------------------------------- call graph helpers --

void CollectCalls(const Expr &e, std::set<std::string> &out);
void CollectCalls(const Block &b, std::set<std::string> &out);
void CollectCalls(const Stmt &s, std::set<std::string> &out);

void CollectCalls(const Expr &e, std::set<std::string> &out) {
  switch (e.kind) {
    case Expr::Kind::Call:
      out.insert(e.name);
      for (const auto &a : e.args) CollectCalls(*a, out);
      return;
    case Expr::Kind::Unary:
      CollectCalls(*e.lhs, out);
      return;
    case Expr::Kind::Binary:
      CollectCalls(*e.lhs, out);
      CollectCalls(*e.rhs, out);
      return;
    default:
      return;
  }
}

void CollectCalls(const Stmt &s, std::set<std::string> &out) {
  if (s.expr) CollectCalls(*s.expr, out);
  if (s.block) CollectCalls(*s.block, out);
  if (s.then_stmt) CollectCalls(*s.then_stmt, out);
  if (s.else_stmt) CollectCalls(*s.else_stmt, out);
  if (s.body_stmt) CollectCalls(*s.body_stmt, out);
}

void CollectCalls(const Block &b, std::set<std::string> &out) {
  for (const Stmt &s : b.items) CollectCalls(s, out);
}

// Emits callees before callers so that Koopa IR never references a function
// before it is defined.
std::vector<const FuncDef *> OrderFunctions(const Program &p) {
  std::map<std::string, const FuncDef *> by_name;
  for (const FuncDef &f : p.funcs) by_name[f.name] = &f;

  std::vector<const FuncDef *> order;
  std::set<std::string> done, active;

  std::function<void(const FuncDef *)> visit = [&](const FuncDef *f) {
    if (done.count(f->name) || active.count(f->name)) return;
    active.insert(f->name);
    std::set<std::string> calls;
    if (f->body) CollectCalls(*f->body, calls);
    for (const std::string &c : calls) {
      const auto it = by_name.find(c);
      if (it != by_name.end()) visit(it->second);
    }
    active.erase(f->name);
    done.insert(f->name);
    order.push_back(f);
  };

  for (const FuncDef &f : p.funcs) visit(&f);
  return order;
}

// ------------------------------------------------------------- koopa output --

struct KoopaSym {
  bool is_const = false;
  bool is_global = false;
  int32_t value = 0;
  std::string alloc;
};

class KoopaGen {
 public:
  std::string Run(const Program &p) {
    for (const FuncDef &f : p.funcs) {
      funcs_[f.name] = FuncSig{f.is_void, static_cast<int>(f.params.size())};
      defined_.insert(f.name);
    }
    for (const auto &b : BuiltinTable()) funcs_.insert({b.first, b.second});
    for (const GlobalVar &g : p.globals) {
      if (g.is_const) globals_const_[g.name] = g.init;
      else globals_var_.insert(g.name);
    }

    std::ostringstream body;
    for (const FuncDef *f : OrderFunctions(p)) {
      if (!f->is_proto) body << GenFunction(*f);
    }

    std::ostringstream out;
    for (const std::string &d : decls_) out << d << "\n";
    for (const GlobalVar &g : p.globals) {
      if (g.is_const) continue;
      out << "global @" << g.name << " = alloc i32, "
          << (g.has_init ? g.init : 0) << "\n";
    }
    out << body.str();
    return out.str();
  }

 private:
  static const std::map<std::string, FuncSig> &BuiltinTable() {
    static const std::map<std::string, FuncSig> table = {
        {"putint", {true, 1}},   {"putch", {true, 1}},
        {"getint", {false, 0}},  {"getch", {false, 0}},
        {"starttime", {true, 0}}, {"stoptime", {true, 0}},
    };
    return table;
  }
  std::string GenFunction(const FuncDef &f) {
    blocks_.clear();
    scopes_.clear();
    used_allocs_.clear();
    // Koopa IR forbids a local symbol from sharing a name with a global one,
    // so local allocas must be renamed around globals and functions.
    for (const auto &g : globals_var_) used_allocs_.insert(g);
    for (const auto &f2 : funcs_) used_allocs_.insert(f2.first);
    entry_allocs_.clear();
    param_stores_.clear();
    loops_.clear();
    next_val_ = 0;
    next_block_ = 0;
    sc_counter_ = 0;
    cur_ = -1;
    cur_func_ = f.name;

    blocks_.push_back(BB{"entry", {}, false});
    cur_ = 0;
    scopes_.emplace_back();
    for (std::size_t i = 0; i < f.params.size(); ++i) {
      KoopaSym sym;
      sym.alloc = NewAlloc(f.params[i]);
      scopes_.back()[f.params[i]] = sym;
      entry_allocs_.push_back(sym.alloc + " = alloc i32");
      param_stores_.push_back("store @arg" + std::to_string(i) + ", " + sym.alloc);
    }
    GenBlock(*f.body, /*new_scope=*/false);
    if (Open()) {
      blocks_[cur_].lines.push_back(f.is_void ? "ret" : "ret 0");
    }

    std::vector<std::string> entry = entry_allocs_;
    entry.insert(entry.end(), param_stores_.begin(), param_stores_.end());
    entry.insert(entry.end(), blocks_[0].lines.begin(), blocks_[0].lines.end());

    std::ostringstream os;
    os << "fun @" << f.name << "(";
    for (std::size_t i = 0; i < f.params.size(); ++i) {
      if (i) os << ", ";
      os << "@arg" << i << ": i32";
    }
    os << ")" << (f.is_void ? "" : ": i32") << " {\n";
    for (std::size_t i = 0; i < blocks_.size(); ++i) {
      os << "%" << blocks_[i].name << ":\n";
      const std::vector<std::string> &lines = (i == 0) ? entry : blocks_[i].lines;
      for (const std::string &l : lines) os << "  " << l << "\n";
    }
    os << "}\n";
    return os.str();
  }

  struct BB {
    std::string name;
    std::vector<std::string> lines;
    bool closed;
  };

  int NewBlock() {
    blocks_.push_back(BB{"bb" + std::to_string(next_block_++), {}, false});
    return static_cast<int>(blocks_.size()) - 1;
  }
  bool Open() const { return cur_ >= 0 && !blocks_[cur_].closed; }
  void Switch(int b) { cur_ = b; }
  void EnsureOpen() {
    if (!Open()) Switch(NewBlock());
  }
  std::string Ref(int b) const { return "%" + blocks_[b].name; }

  void EmitLine(const std::string &text) {
    EnsureOpen();
    blocks_[cur_].lines.push_back(text);
  }
  void Term(const std::string &text) {
    EnsureOpen();
    blocks_[cur_].lines.push_back(text);
    blocks_[cur_].closed = true;
  }

  void GenBlock(const Block &b, bool new_scope) {
    if (new_scope) scopes_.emplace_back();
    for (const Stmt &s : b.items) {
      if (!Open()) break;
      GenStmt(s);
    }
    if (new_scope) scopes_.pop_back();
  }

  void GenStmt(const Stmt &s) {
    switch (s.kind) {
      case Stmt::Kind::Decl: {
        if (s.is_const) {
          KoopaSym sym;
          sym.is_const = true;
          sym.value = EvalConst(*s.expr);
          scopes_.back()[s.name] = sym;
        } else {
          KoopaSym sym;
          sym.alloc = NewAlloc(s.name);
          scopes_.back()[s.name] = sym;
          entry_allocs_.push_back(sym.alloc + " = alloc i32");
          if (s.expr) {
            const std::string v = GenExpr(*s.expr);
            EmitLine("store " + v + ", " + sym.alloc);
          }
        }
        return;
      }
      case Stmt::Kind::Assign: {
        const KoopaSym &sym = Lookup(s.name);
        if (sym.is_const) {
          throw CompileError("cannot assign to constant '" + s.name + "'");
        }
        const std::string v = GenExpr(*s.expr);
        EmitLine("store " + v + ", " + sym.alloc);
        return;
      }
      case Stmt::Kind::Return: {
        if (s.expr) {
          const std::string v = GenExpr(*s.expr);
          Term("ret " + v);
        } else {
          Term("ret");
        }
        return;
      }
      case Stmt::Kind::ExprStmt:
        if (s.expr) GenExpr(*s.expr);
        return;
      case Stmt::Kind::Block:
        GenBlock(*s.block, /*new_scope=*/true);
        return;
      case Stmt::Kind::Break:
        if (loops_.empty()) throw CompileError("'break' outside a loop");
        Term("jump " + Ref(loops_.back().second));
        return;
      case Stmt::Kind::Continue:
        if (loops_.empty()) throw CompileError("'continue' outside a loop");
        Term("jump " + Ref(loops_.back().first));
        return;
      case Stmt::Kind::If: {
        const std::string cond = GenExpr(*s.expr);
        const int then_b = NewBlock();
        const int else_b = s.else_stmt ? NewBlock() : -1;
        const int end_b = NewBlock();
        Term("br " + cond + ", " + Ref(then_b) + ", " +
             (else_b >= 0 ? Ref(else_b) : Ref(end_b)));
        Switch(then_b);
        GenStmt(*s.then_stmt);
        if (Open()) Term("jump " + Ref(end_b));
        if (else_b >= 0) {
          Switch(else_b);
          GenStmt(*s.else_stmt);
          if (Open()) Term("jump " + Ref(end_b));
        }
        Switch(end_b);
        return;
      }
      case Stmt::Kind::While: {
        const int cond_b = NewBlock();
        const int body_b = NewBlock();
        const int end_b = NewBlock();
        Term("jump " + Ref(cond_b));
        Switch(cond_b);
        const std::string cond = GenExpr(*s.expr);
        Term("br " + cond + ", " + Ref(body_b) + ", " + Ref(end_b));
        loops_.push_back({cond_b, end_b});
        Switch(body_b);
        GenStmt(*s.body_stmt);
        loops_.pop_back();
        if (Open()) Term("jump " + Ref(cond_b));
        Switch(end_b);
        return;
      }
    }
  }

  KoopaSym Lookup(const std::string &name) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
      const auto f = it->find(name);
      if (f != it->end()) return f->second;
    }
    const auto gc = globals_const_.find(name);
    if (gc != globals_const_.end()) {
      static KoopaSym sym;
      sym = KoopaSym{};
      sym.is_const = true;
      sym.value = gc->second;
      return sym;
    }
    if (globals_var_.count(name)) {
      static KoopaSym sym;
      sym = KoopaSym{};
      sym.is_global = true;
      sym.alloc = "@" + name;
      return sym;
    }
    throw CompileError("undefined variable '" + name + "'");
  }

  std::string NewAlloc(const std::string &name) {
    if (used_allocs_.insert(name).second) return "@" + name;
    for (int k = 1;; ++k) {
      const std::string cand = name + "_" + std::to_string(k);
      if (used_allocs_.insert(cand).second) return "@" + cand;
    }
  }

  std::string NewValue() { return "%" + std::to_string(next_val_++); }

  std::string Emit(const std::string &text) {
    const std::string name = NewValue();
    EmitLine(name + " = " + text);
    return name;
  }

  // Short-circuit evaluation of && / ||: the right operand runs in its own
  // block, and a temporary holds the result.
  std::string GenShortCircuit(const Expr &e, bool is_and) {
    const std::string tmp = "@sc" + std::to_string(sc_counter_++);
    entry_allocs_.push_back(tmp + " = alloc i32");
    const std::string l = GenExpr(*e.lhs);
    const std::string c = Emit("ne " + l + ", 0");
    const int rhs_b = NewBlock();
    const int short_b = NewBlock();
    const int end_b = NewBlock();
    Term("br " + c + ", " + Ref(is_and ? rhs_b : short_b) + ", " +
         Ref(is_and ? short_b : rhs_b));
    Switch(rhs_b);
    const std::string r = GenExpr(*e.rhs);
    const std::string rv = Emit("ne " + r + ", 0");
    EmitLine("store " + rv + ", " + tmp);
    Term("jump " + Ref(end_b));
    Switch(short_b);
    EmitLine(std::string("store ") + (is_and ? "0" : "1") + ", " + tmp);
    Term("jump " + Ref(end_b));
    Switch(end_b);
    return Emit("load " + tmp);
  }

  int32_t EvalConst(const Expr &e) const {
    switch (e.kind) {
      case Expr::Kind::Num:
        return e.value;
      case Expr::Kind::Var: {
        const KoopaSym &sym = Lookup(e.name);
        if (!sym.is_const) throw CompileError("'" + e.name + "' is not a constant");
        return sym.value;
      }
      case Expr::Kind::Unary: {
        const int32_t v = EvalConst(*e.lhs);
        if (e.uop == '+') return v;
        if (e.uop == '-') return static_cast<int32_t>(0u - static_cast<uint32_t>(v));
        return v == 0 ? 1 : 0;
      }
      case Expr::Kind::Binary: {
        const int32_t a = EvalConst(*e.lhs);
        const int32_t b = EvalConst(*e.rhs);
        switch (e.op) {
          case BinOp::Add: return static_cast<int32_t>(static_cast<uint32_t>(a) + static_cast<uint32_t>(b));
          case BinOp::Sub: return static_cast<int32_t>(static_cast<uint32_t>(a) - static_cast<uint32_t>(b));
          case BinOp::Mul: return static_cast<int32_t>(static_cast<uint32_t>(a) * static_cast<uint32_t>(b));
          case BinOp::Div: return TruncDiv(a, b);
          case BinOp::Rem: return TruncRem(a, b);
          case BinOp::Lt: return a < b ? 1 : 0;
          case BinOp::Gt: return a > b ? 1 : 0;
          case BinOp::Le: return a <= b ? 1 : 0;
          case BinOp::Ge: return a >= b ? 1 : 0;
          case BinOp::Eq: return a == b ? 1 : 0;
          case BinOp::Ne: return a != b ? 1 : 0;
          case BinOp::LAnd: return (a != 0 && b != 0) ? 1 : 0;
          case BinOp::LOr: return (a != 0 || b != 0) ? 1 : 0;
        }
        break;
      }
      case Expr::Kind::Call:
        break;
    }
    throw CompileError("internal error: cannot fold expression");
  }

  std::string GenExpr(const Expr &e) {
    switch (e.kind) {
      case Expr::Kind::Num:
        return std::to_string(e.value);
      case Expr::Kind::Var: {
        const KoopaSym &sym = Lookup(e.name);
        if (sym.is_const) return std::to_string(sym.value);
        return Emit("load " + sym.alloc);
      }
      case Expr::Kind::Call: {
        const FuncSig &sig = LookupFunc(e.name);
        std::string arglist;
        for (std::size_t i = 0; i < e.args.size(); ++i) {
          if (i) arglist += ", ";
          arglist += GenExpr(*e.args[i]);
        }
        if (sig.is_void) {
          EmitLine("call @" + e.name + "(" + arglist + ")");
          return "0";
        }
        return Emit("call @" + e.name + "(" + arglist + ")");
      }
      case Expr::Kind::Unary: {
        if (e.uop == '+') return GenExpr(*e.lhs);
        const std::string v = GenExpr(*e.lhs);
        if (e.uop == '-') return Emit("sub 0, " + v);
        return Emit("eq " + v + ", 0");
      }
      case Expr::Kind::Binary: {
        if (e.op == BinOp::LAnd) return GenShortCircuit(e, true);
        if (e.op == BinOp::LOr) return GenShortCircuit(e, false);
        const std::string l = GenExpr(*e.lhs);
        const std::string r = GenExpr(*e.rhs);
        switch (e.op) {
          case BinOp::Add: return Emit("add " + l + ", " + r);
          case BinOp::Sub: return Emit("sub " + l + ", " + r);
          case BinOp::Mul: return Emit("mul " + l + ", " + r);
          case BinOp::Div: return Emit("div " + l + ", " + r);
          case BinOp::Rem: {
            const std::string q = Emit("div " + l + ", " + r);
            const std::string pr = Emit("mul " + q + ", " + r);
            return Emit("sub " + l + ", " + pr);
          }
          case BinOp::Lt: return Emit("lt " + l + ", " + r);
          case BinOp::Gt: return Emit("gt " + l + ", " + r);
          case BinOp::Le: return Emit("le " + l + ", " + r);
          case BinOp::Ge: return Emit("ge " + l + ", " + r);
          case BinOp::Eq: return Emit("eq " + l + ", " + r);
          case BinOp::Ne: return Emit("ne " + l + ", " + r);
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

  const FuncSig &LookupFunc(const std::string &name) {
    const auto f = funcs_.find(name);
    if (f == funcs_.end()) {
      throw CompileError("call to undefined function '" + name + "'");
    }
    if (!defined_.count(name)) {
      decls_.insert(DeclText(name, f->second));
    }
    return f->second;
  }

  static std::string RepeatI32(int n) {
    std::string s;
    for (int i = 0; i < n; ++i) {
      if (i) s += ", ";
      s += "i32";
    }
    return s;
  }

  static std::string DeclText(const std::string &name, const FuncSig &sig) {
    std::string d = "decl @" + name + "(" + RepeatI32(sig.nparams) + ")";
    if (!sig.is_void) d += ": i32";
    return d;
  }

  std::vector<BB> blocks_;
  std::vector<std::pair<int, int>> loops_;
  std::vector<std::string> entry_allocs_;
  std::vector<std::string> param_stores_;
  std::vector<std::map<std::string, KoopaSym>> scopes_;
  std::set<std::string> used_allocs_;
  std::map<std::string, FuncSig> funcs_;
  std::map<std::string, int32_t> globals_const_;
  std::set<std::string> globals_var_;
  std::set<std::string> decls_;
  std::set<std::string> defined_;
  std::string cur_func_;
  int cur_ = -1;
  int next_block_ = 0;
  int next_val_ = 0;
  int sc_counter_ = 0;
};

// ------------------------------------------------------------ riscv output --

struct RiscvSym {
  bool is_const = false;
  bool is_global = false;
  int32_t value = 0;
  int offset = 0;
};

class RiscvGen {
 public:
  std::string Run(const Program &p) {
    for (const FuncDef &f : p.funcs) {
      funcs_[f.name] = FuncSig{f.is_void, static_cast<int>(f.params.size())};
    }
    for (const auto &b : BuiltinTable()) funcs_.insert({b.first, b.second});
    for (const GlobalVar &g : p.globals) {
      if (g.is_const) globals_const_[g.name] = g.init;
      else globals_var_.insert(g.name);
    }

    std::ostringstream out;
    bool has_data = false;
    for (const GlobalVar &g : p.globals) {
      if (g.is_const) continue;
      if (!has_data) {
        out << "  .data\n";
        has_data = true;
      }
      out << "  .globl " << g.name << "\n";
      out << "  .align 2\n";
      out << g.name << ":\n";
      out << "  .word " << (g.has_init ? g.init : 0) << "\n";
    }
    out << "  .text\n";
    for (const FuncDef *f : OrderFunctions(p)) {
      if (!f->is_proto) out << GenFunction(*f);
    }
    return out.str();
  }

 private:
  static const std::map<std::string, FuncSig> &BuiltinTable() {
    static const std::map<std::string, FuncSig> table = {
        {"putint", {true, 1}},    {"putch", {true, 1}},
        {"getint", {false, 0}},   {"getch", {false, 0}},
        {"starttime", {true, 0}}, {"stoptime", {true, 0}},
    };
    return table;
  }
  std::string GenFunction(const FuncDef &f) {
    scopes_.clear();
    loops_.clear();
    slots_ = 0;
    cur_func_ = f.name;

    os_buf_.str("");
    os_buf_.clear();

    scopes_.emplace_back();
    std::vector<int> param_offsets;
    for (std::size_t i = 0; i < f.params.size(); ++i) {
      RiscvSym sym;
      sym.offset = slots_++ * 4;
      scopes_.back()[f.params[i]] = sym;
      param_offsets.push_back(sym.offset);
    }
    GenBlock(*f.body, /*new_scope=*/false);
    os_buf_ << "  j .Lret_" << f.name << "\n";

    const int frame = ((slots_ * 4) + 15) / 16 * 16;

    std::ostringstream pstore;
    for (std::size_t i = 0; i < param_offsets.size(); ++i) {
      if (i < 8) {
        pstore << "  sw a" << i << ", " << param_offsets[i] << "(s0)\n";
      } else {
        // extra arguments live on the caller's stack, right above our frame
        pstore << "  lw t0, " << (32 + frame + 4 * static_cast<int>(i - 8))
               << "(s0)\n";
        pstore << "  sw t0, " << param_offsets[i] << "(s0)\n";
      }
    }
    std::ostringstream out;
    out << "  .globl " << f.name << "\n";
    out << f.name << ":\n";
    out << "  addi sp, sp, -32\n";
    out << "  sw ra, 28(sp)\n";
    out << "  sw s0, 24(sp)\n";
    out << "  sw s1, 20(sp)\n";
    if (frame > 0) out << "  addi sp, sp, -" << frame << "\n";
    out << "  mv s0, sp\n";
    out << pstore.str();
    out << os_buf_.str();
    out << ".Lret_" << f.name << ":\n";
    out << "  mv sp, s0\n";
    if (frame > 0) out << "  addi sp, sp, " << frame << "\n";
    out << "  lw s1, 20(sp)\n";
    out << "  lw s0, 24(sp)\n";
    out << "  lw ra, 28(sp)\n";
    out << "  addi sp, sp, 32\n";
    out << "  ret\n";
    return out.str();
  }

  void GenBlock(const Block &b, bool new_scope) {
    if (new_scope) scopes_.emplace_back();
    for (const Stmt &s : b.items) GenStmt(s);
    if (new_scope) scopes_.pop_back();
  }

  void GenStmt(const Stmt &s) {
    switch (s.kind) {
      case Stmt::Kind::Decl:
        if (s.is_const) {
          RiscvSym sym;
          sym.is_const = true;
          sym.value = EvalConst(*s.expr);
          scopes_.back()[s.name] = sym;
        } else {
          RiscvSym sym;
          sym.offset = slots_++ * 4;
          scopes_.back()[s.name] = sym;
          if (s.expr) {
            GenExpr(*s.expr);
            os_buf_ << "  sw a0, " << sym.offset << "(s0)\n";
          }
        }
        return;
      case Stmt::Kind::Assign: {
        const RiscvSym &sym = Lookup(s.name);
        if (sym.is_const) {
          throw CompileError("cannot assign to constant '" + s.name + "'");
        }
        GenExpr(*s.expr);
        if (sym.is_global) {
          os_buf_ << "  la t1, " << s.name << "\n";
          os_buf_ << "  sw a0, 0(t1)\n";
        } else {
          os_buf_ << "  sw a0, " << sym.offset << "(s0)\n";
        }
        return;
      }
      case Stmt::Kind::Return:
        if (s.expr) GenExpr(*s.expr);
        os_buf_ << "  j .Lret_" << cur_func_ << "\n";
        return;
      case Stmt::Kind::ExprStmt:
        if (s.expr) GenExpr(*s.expr);
        return;
      case Stmt::Kind::Block:
        GenBlock(*s.block, /*new_scope=*/true);
        return;
      case Stmt::Kind::Break:
        if (loops_.empty()) throw CompileError("'break' outside a loop");
        os_buf_ << "  j " << loops_.back().second << "\n";
        return;
      case Stmt::Kind::Continue:
        if (loops_.empty()) throw CompileError("'continue' outside a loop");
        os_buf_ << "  j " << loops_.back().first << "\n";
        return;
      case Stmt::Kind::If: {
        const int id = label_++;
        const std::string lelse = ".Lelse" + std::to_string(id);
        const std::string lend = ".Lend" + std::to_string(id);
        GenExpr(*s.expr);
        if (s.else_stmt) {
          os_buf_ << "  beqz a0, " << lelse << "\n";
          GenStmt(*s.then_stmt);
          os_buf_ << "  j " << lend << "\n";
          os_buf_ << lelse << ":\n";
          GenStmt(*s.else_stmt);
          os_buf_ << lend << ":\n";
        } else {
          os_buf_ << "  beqz a0, " << lend << "\n";
          GenStmt(*s.then_stmt);
          os_buf_ << lend << ":\n";
        }
        return;
      }
      case Stmt::Kind::While: {
        const int id = label_++;
        const std::string lcond = ".Lcond" + std::to_string(id);
        const std::string lend = ".Lend" + std::to_string(id);
        os_buf_ << lcond << ":\n";
        GenExpr(*s.expr);
        os_buf_ << "  beqz a0, " << lend << "\n";
        loops_.push_back({lcond, lend});
        GenStmt(*s.body_stmt);
        loops_.pop_back();
        os_buf_ << "  j " << lcond << "\n";
        os_buf_ << lend << ":\n";
        return;
      }
    }
  }

  RiscvSym Lookup(const std::string &name) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
      const auto f = it->find(name);
      if (f != it->end()) return f->second;
    }
    const auto gc = globals_const_.find(name);
    if (gc != globals_const_.end()) {
      static RiscvSym sym;
      sym = RiscvSym{};
      sym.is_const = true;
      sym.value = gc->second;
      return sym;
    }
    if (globals_var_.count(name)) {
      static RiscvSym sym;
      sym = RiscvSym{};
      sym.is_global = true;
      return sym;
    }
    throw CompileError("undefined variable '" + name + "'");
  }

  int32_t EvalConst(const Expr &e) const {
    switch (e.kind) {
      case Expr::Kind::Num:
        return e.value;
      case Expr::Kind::Var: {
        const RiscvSym &sym = Lookup(e.name);
        if (!sym.is_const) throw CompileError("'" + e.name + "' is not a constant");
        return sym.value;
      }
      case Expr::Kind::Unary: {
        const int32_t v = EvalConst(*e.lhs);
        if (e.uop == '+') return v;
        if (e.uop == '-') return static_cast<int32_t>(0u - static_cast<uint32_t>(v));
        return v == 0 ? 1 : 0;
      }
      case Expr::Kind::Binary: {
        const int32_t a = EvalConst(*e.lhs);
        const int32_t b = EvalConst(*e.rhs);
        switch (e.op) {
          case BinOp::Add: return static_cast<int32_t>(static_cast<uint32_t>(a) + static_cast<uint32_t>(b));
          case BinOp::Sub: return static_cast<int32_t>(static_cast<uint32_t>(a) - static_cast<uint32_t>(b));
          case BinOp::Mul: return static_cast<int32_t>(static_cast<uint32_t>(a) * static_cast<uint32_t>(b));
          case BinOp::Div: return TruncDiv(a, b);
          case BinOp::Rem: return TruncRem(a, b);
          case BinOp::Lt: return a < b ? 1 : 0;
          case BinOp::Gt: return a > b ? 1 : 0;
          case BinOp::Le: return a <= b ? 1 : 0;
          case BinOp::Ge: return a >= b ? 1 : 0;
          case BinOp::Eq: return a == b ? 1 : 0;
          case BinOp::Ne: return a != b ? 1 : 0;
          case BinOp::LAnd: return (a != 0 && b != 0) ? 1 : 0;
          case BinOp::LOr: return (a != 0 || b != 0) ? 1 : 0;
        }
        break;
      }
      case Expr::Kind::Call:
        break;
    }
    throw CompileError("internal error: cannot fold expression");
  }

  void GenShortCircuit(const Expr &e) {
    const int id = label_++;
    const std::string lshort = ".Lsc" + std::to_string(id);
    const std::string lend = ".Lscend" + std::to_string(id);
    const bool is_and = (e.op == BinOp::LAnd);
    GenExpr(*e.lhs);
    os_buf_ << (is_and ? "  beqz a0, " : "  bnez a0, ") << lshort << "\n";
    GenExpr(*e.rhs);
    os_buf_ << "  snez a0, a0\n";
    os_buf_ << "  j " << lend << "\n";
    os_buf_ << lshort << ":\n";
    os_buf_ << "  li a0, " << (is_and ? 0 : 1) << "\n";
    os_buf_ << lend << ":\n";
  }

  void Push() {
    os_buf_ << "  addi sp, sp, -4\n";
    os_buf_ << "  sw a0, 0(sp)\n";
  }
  void PopTo(const std::string &reg) {
    os_buf_ << "  lw " << reg << ", 0(sp)\n";
    os_buf_ << "  addi sp, sp, 4\n";
  }

  void GenExpr(const Expr &e) {
    switch (e.kind) {
      case Expr::Kind::Num:
        os_buf_ << "  li a0, " << e.value << "\n";
        return;
      case Expr::Kind::Var: {
        const RiscvSym &sym = Lookup(e.name);
        if (sym.is_const) {
          os_buf_ << "  li a0, " << sym.value << "\n";
        } else if (sym.is_global) {
          os_buf_ << "  la t1, " << e.name << "\n";
          os_buf_ << "  lw a0, 0(t1)\n";
        } else {
          os_buf_ << "  lw a0, " << sym.offset << "(s0)\n";
        }
        return;
      }
      case Expr::Kind::Call: {
        const int n = static_cast<int>(e.args.size());
        const int nreg = n < 8 ? n : 8;
        const int nstack = n - nreg;

        os_buf_ << "  andi s1, sp, 15\n";
        os_buf_ << "  sub sp, sp, s1\n";

        // register arguments, evaluated left to right
        for (int i = 0; i < nreg; ++i) {
          GenExpr(*e.args[i]);
          Push();
        }
        // stack arguments go below them, pushed in reverse so that the 9th
        // argument (arg8) ends up at 0(sp) as the ABI requires
        for (int i = n - 1; i >= nreg; --i) {
          GenExpr(*e.args[i]);
          Push();
        }
        // register arguments now sit above the stack arguments
        for (int i = 0; i < nreg; ++i) {
          const int off = nstack * 4 + (nreg - 1 - i) * 4;
          os_buf_ << "  lw a" << i << ", " << off << "(sp)\n";
        }
        os_buf_ << "  call " << e.name << "\n";
        if (n > 0) os_buf_ << "  addi sp, sp, " << n * 4 << "\n";
        os_buf_ << "  add sp, sp, s1\n";
        return;
      }
      case Expr::Kind::Unary:
        GenExpr(*e.lhs);
        if (e.uop == '-') os_buf_ << "  neg a0, a0\n";
        else if (e.uop == '!') os_buf_ << "  seqz a0, a0\n";
        return;
      case Expr::Kind::Binary:
        break;
    }

    if (e.op == BinOp::LAnd || e.op == BinOp::LOr) {
      GenShortCircuit(e);
      return;
    }

    GenExpr(*e.lhs);
    Push();
    GenExpr(*e.rhs);
    PopTo("t0");

    switch (e.op) {
      case BinOp::Add: os_buf_ << "  add a0, t0, a0\n"; return;
      case BinOp::Sub: os_buf_ << "  sub a0, t0, a0\n"; return;
      case BinOp::Mul: os_buf_ << "  mul a0, t0, a0\n"; return;
      case BinOp::Div: os_buf_ << "  div a0, t0, a0\n"; return;
      case BinOp::Rem:
        os_buf_ << "  div t1, t0, a0\n";
        os_buf_ << "  mul t1, t1, a0\n";
        os_buf_ << "  sub a0, t0, t1\n";
        return;
      case BinOp::Lt:  os_buf_ << "  slt a0, t0, a0\n"; return;
      case BinOp::Gt:  os_buf_ << "  slt a0, a0, t0\n"; return;
      case BinOp::Le:
        os_buf_ << "  slt a0, a0, t0\n";
        os_buf_ << "  xori a0, a0, 1\n";
        return;
      case BinOp::Ge:
        os_buf_ << "  slt a0, t0, a0\n";
        os_buf_ << "  xori a0, a0, 1\n";
        return;
      case BinOp::Eq:
        os_buf_ << "  xor a0, t0, a0\n";
        os_buf_ << "  seqz a0, a0\n";
        return;
      case BinOp::Ne:
        os_buf_ << "  xor a0, t0, a0\n";
        os_buf_ << "  snez a0, a0\n";
        return;
      case BinOp::LAnd:
        os_buf_ << "  snez t0, t0\n";
        os_buf_ << "  snez a0, a0\n";
        os_buf_ << "  and a0, t0, a0\n";
        return;
      case BinOp::LOr:
        os_buf_ << "  snez t0, t0\n";
        os_buf_ << "  snez a0, a0\n";
        os_buf_ << "  or a0, t0, a0\n";
        return;
    }
  }

  std::vector<std::map<std::string, RiscvSym>> scopes_;
  std::vector<std::pair<std::string, std::string>> loops_;
  std::map<std::string, FuncSig> funcs_;
  std::map<std::string, int32_t> globals_const_;
  std::set<std::string> globals_var_;
  std::ostringstream os_buf_;
  std::string cur_func_;
  int slots_ = 0;
  int label_ = 0;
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
    src.erase(0, 3);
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
    Program program = parser.ParseProgram();

    std::string text;
    if (mode == "-koopa") {
      KoopaGen gen;
      text = gen.Run(program);
    } else {
      RiscvGen gen;
      text = gen.Run(program);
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
