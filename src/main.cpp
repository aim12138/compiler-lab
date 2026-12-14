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
  LBracket,
  RBracket,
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
      } else if (c == '(' || c == ')' || c == '[' || c == ']' || c == '{' ||
                 c == '}') {
        const Tok k = (c == '(')   ? Tok::LParen
                      : (c == ')') ? Tok::RParen
                      : (c == '[') ? Tok::LBracket
                      : (c == ']') ? Tok::RBracket
                      : (c == '{') ? Tok::LBrace
                                   : Tok::RBrace;
        out.push_back(Token{k, 0, std::string(1, c), line_});
        ++pos_;
      } else if (static_cast<unsigned char>(c) >= 0x80) {
        // non-ASCII byte (e.g. a UTF-8 comment): skip it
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
  enum class Kind { Num, Var, Call, Unary, Binary, Index } kind;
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
  static std::unique_ptr<Expr> Index(std::unique_ptr<Expr> base,
                                     std::unique_ptr<Expr> idx) {
    auto e = std::make_unique<Expr>();
    e->kind = Kind::Index;
    e->lhs = std::move(base);
    e->rhs = std::move(idx);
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

// Initialiser for scalars and arrays: either a single expression or a brace
// list (which may nest).
struct InitVal {
  bool is_list = false;
  std::unique_ptr<Expr> expr;
  std::vector<std::unique_ptr<InitVal>> items;
};

struct Stmt {
  enum class Kind { Decl, Assign, Return, ExprStmt, Block, If, While, Break, Continue } kind;
  bool is_const = false;
  std::string name;
  std::unique_ptr<Expr> expr;
  std::unique_ptr<Expr> target;                       // assignment lvalue
  std::vector<std::unique_ptr<Expr>> dims;            // array dimensions
  std::unique_ptr<InitVal> init;                      // declaration initialiser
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
  std::vector<bool> ptr;  // per-parameter: true when the parameter is a pointer
};

struct Param {
  std::string name;
  std::vector<std::unique_ptr<Expr>> dims;  // empty: scalar; [nullptr,...]: array
};

struct FuncDef {
  bool is_void = false;
  bool is_proto = false;
  std::string name;
  std::vector<Param> params;
  std::unique_ptr<Block> body;
};

struct GlobalVar {
  bool is_const = false;
  std::string name;
  std::vector<std::unique_ptr<Expr>> dims;  // empty for scalars
  std::vector<int> resolved_dims;
  bool has_init = false;
  int32_t init = 0;                 // scalar initialiser
  std::vector<int32_t> init_flat;   // array initialiser (row-major, padded)
};

struct ConstArray {
  std::vector<int> dims;
  std::vector<int32_t> elems;
};

struct Program {
  std::vector<GlobalVar> globals;
  std::vector<FuncDef> funcs;
};

// C initialiser semantics matching clang/gcc: unbraced scalars fill the array
// flat in row-major order (brace elision).  A braced list initialises the
// largest sub-aggregate that starts at the current position and is no bigger
// than one member of the current level; if the position is not on any
// sub-aggregate boundary, the braces wrap a single scalar.  A braced
// sub-aggregate always occupies its full extent (even "{}"); excess
// initialisers inside it are dropped.
template <typename F>
const Expr *FirstScalarOf(const InitVal &iv) {
  const InitVal *cur = &iv;
  while (cur->is_list) {
    if (cur->items.empty()) return nullptr;
    cur = cur->items[0].get();
  }
  return cur->expr.get();
}

template <typename F>
void FillRange(const std::vector<std::unique_ptr<InitVal>> &items,
               const std::vector<std::size_t> &strides, std::size_t &pos,
               std::size_t end, std::size_t mi, F emit) {
  // strides is descending: member size at each level, ending with 1.  mi is
  // the index of the current level's member size (passed by index, not value,
  // because a dimension of 1 makes consecutive strides equal).
  for (const auto &ip : items) {
    if (pos >= end) break;
    const InitVal &item = *ip;
    if (!item.is_list) {
      emit(pos, *item.expr);
      ++pos;
      continue;
    }
    // largest sub-aggregate stride <= member_stride that aligns with pos
    std::size_t t = 1;
    std::size_t ti = strides.size() - 1;
    for (std::size_t k = mi; k < strides.size(); ++k) {
      if (pos % strides[k] == 0) {
        t = strides[k];
        ti = k;
        break;
      }
    }
    if (t == 1) {
      const Expr *e = FirstScalarOf<F>(item);
      if (e) emit(pos, *e);
      ++pos;
    } else {
      const std::size_t sub_end = pos + t;
      FillRange(item.items, strides, pos, sub_end, ti + 1, emit);
      pos = sub_end;
    }
  }
}

template <typename F>
void WalkInit(const InitVal &iv, const std::vector<int> &dims, int level,
              std::size_t &pos, std::size_t total, F emit) {
  if (dims.empty()) {
    const Expr *e = FirstScalarOf<F>(iv);
    if (e && pos < total) emit(pos, *e);
    ++pos;
    return;
  }
  if (!iv.is_list) {
    if (pos < total) emit(pos, *iv.expr);
    ++pos;
    return;
  }
  // member size at each level (descending), ending with the scalar stride 1
  std::vector<std::size_t> strides;
  std::size_t s = 1;
  for (auto it = dims.rbegin(); it != dims.rend(); ++it) {
    s *= static_cast<std::size_t>(*it);
    strides.push_back(s);
  }
  std::reverse(strides.begin(), strides.end());  // [total, ..., dims.back(), 1]
  strides.push_back(1);
  FillRange(iv.items, strides, pos, total, 1, emit);
}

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

  std::vector<std::unique_ptr<Expr>> ParseDims() {
    std::vector<std::unique_ptr<Expr>> dims;
    while (Accept(Tok::LBracket)) {
      if (Accept(Tok::RBracket)) {
        dims.push_back(nullptr);  // '[]' is only valid for parameters
      } else {
        dims.push_back(ParseExp());
        Expect(Tok::RBracket, "']'");
      }
    }
    return dims;
  }

  // Infers the dimensions of an unsized array from its initialiser.
  void ApplyInferredDims(std::vector<std::unique_ptr<Expr>> &dims,
                         const InitVal &iv) {
    std::size_t first_unsized = dims.size();
    for (std::size_t i = 0; i < dims.size(); ++i) {
      if (!dims[i]) {
        first_unsized = i;
        break;
      }
    }
    if (first_unsized == dims.size()) return;
    std::vector<int> probe;
    int known = 1;
    for (std::size_t i = 0; i < dims.size(); ++i) {
      if (i == first_unsized) {
        probe.push_back(1 << 20);  // placeholder; only inner strides matter
      } else {
        if (!dims[i]) throw CompileError("cannot infer array size from initialiser");
        const int d = EvalGlobalConst(*dims[i]);
        probe.push_back(d);
        if (i > first_unsized) known *= d;
      }
    }
    std::size_t pos = 0;
    WalkInit(iv, probe, 0, pos, static_cast<std::size_t>(1) << 30,
             [](std::size_t, const Expr &) {});
    const int inferred =
        known > 0 ? static_cast<int>((pos + known - 1) / known)
                  : static_cast<int>(pos);
    dims[first_unsized] = Expr::Num(inferred);
  }

  std::unique_ptr<InitVal> ParseInitVal() {
    auto v = std::make_unique<InitVal>();
    if (Accept(Tok::LBrace)) {
      v->is_list = true;
      if (!Accept(Tok::RBrace)) {
        for (;;) {
          v->items.push_back(ParseInitVal());
          if (!Accept(Tok::Comma)) break;
          if (Peek().kind == Tok::RBrace) break;  // trailing comma
        }
        Expect(Tok::RBrace, "'}'");
      }
    } else {
      v->expr = ParseExp();
    }
    return v;
  }

  void ParseGlobalDecl(Program &p) {
    const bool is_const = Accept(Tok::Const);
    Expect(Tok::Int, "'int'");
    for (;;) {
      GlobalVar g;
      g.is_const = is_const;
      g.name = ExpectIdent("identifier");
      g.dims = ParseDims();
      if (Accept(Tok::Assign)) {
        g.has_init = true;
        auto iv = ParseInitVal();
        if (!g.dims.empty()) ApplyInferredDims(g.dims, *iv);
        for (const auto &d : g.dims) {
          g.resolved_dims.push_back(EvalGlobalConst(*d));
        }
        if (g.dims.empty()) {
          if (iv->is_list) {
            throw CompileError("scalar '" + g.name + "' cannot use a brace list");
          }
          g.init = EvalGlobalConst(*iv->expr);
        } else {
          std::size_t total = 1;
          for (int d : g.resolved_dims) total *= static_cast<std::size_t>(d);
          g.init_flat.assign(total, 0);
          std::size_t pos = 0;
          FillConstInit(*iv, g.resolved_dims, 0, pos, g.init_flat);
        }
      } else {
        for (const auto &d : g.dims) {
          if (!d) throw CompileError("global array '" + g.name + "' needs a size");
          g.resolved_dims.push_back(EvalGlobalConst(*d));
        }
        if (is_const) throw CompileError("const '" + g.name + "' must be initialised");
      }
      if (g.is_const) {
        if (g.dims.empty()) {
          global_consts_[g.name] = g.init;
        } else {
          global_const_arrays_[g.name] =
              std::make_pair(g.resolved_dims, g.init_flat);
        }
      }
      p.globals.push_back(std::move(g));
      if (!Accept(Tok::Comma)) break;
    }
    Expect(Tok::Semi, "';'");
  }

  // Flattens a (nested) initialiser into row-major order, padding with zeros.
  void FillConstInit(const InitVal &iv, const std::vector<int> &dims, int level,
                     std::size_t &pos, std::vector<int32_t> &out) {
    WalkInit(iv, dims, level, pos, out.size(),
             [&](std::size_t i, const Expr &e) {
               out[i] = EvalGlobalConst(e);
             });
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
      case Expr::Kind::Index: {
        const Expr *base = e.lhs.get();
        while (base->kind == Expr::Kind::Index) base = base->lhs.get();
        if (base->kind != Expr::Kind::Var) {
          throw CompileError("unsupported constant array access");
        }
        const auto it = global_const_arrays_.find(base->name);
        if (it == global_const_arrays_.end()) {
          throw CompileError("'" + base->name + "' is not a constant array");
        }
        std::vector<int32_t> idx;
        const Expr *cur = &e;
        while (cur->kind == Expr::Kind::Index) {
          idx.push_back(EvalGlobalConst(*cur->rhs));
          cur = cur->lhs.get();
        }
        int flat = 0;
        for (std::size_t k = 0; k < idx.size(); ++k) {
          flat = flat * it->second.first[k] + idx[k];
        }
        return it->second.second[static_cast<std::size_t>(flat)];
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
        Param prm;
        prm.name = ExpectIdent("parameter name");
        prm.dims = ParseDims();
        f.params.push_back(std::move(prm));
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
      s.dims = ParseDims();
      if (is_const) {
        Expect(Tok::Assign, "'='");
        s.init = ParseInitVal();
        ApplyInferredDims(s.dims, *s.init);
      } else if (Accept(Tok::Assign)) {
        s.init = ParseInitVal();
        ApplyInferredDims(s.dims, *s.init);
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
    Stmt s;
    std::unique_ptr<Expr> lhs = ParseExp();
    if (Accept(Tok::Assign)) {
      if (lhs->kind != Expr::Kind::Var && lhs->kind != Expr::Kind::Index) {
        Fail("invalid assignment target");
      }
      s.kind = Stmt::Kind::Assign;
      s.target = std::move(lhs);
      s.expr = ParseExp();
      Expect(Tok::Semi, "';'");
      return s;
    }
    s.kind = Stmt::Kind::ExprStmt;
    s.expr = std::move(lhs);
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
      std::unique_ptr<Expr> e = Expr::Var(name);
      while (Accept(Tok::LBracket)) {
        auto idx = ParseExp();
        Expect(Tok::RBracket, "']'");
        e = Expr::Index(std::move(e), std::move(idx));
      }
      return e;
    }
    Fail("expected an expression");
    return nullptr;
  }

  std::vector<Token> toks_;
  std::size_t i_ = 0;
  std::map<std::string, int32_t> global_consts_;
  std::map<std::string, std::pair<std::vector<int>, std::vector<int32_t>>>
      global_const_arrays_;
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

// --------------------------------------------------------- array utilities --

std::vector<int> StripFirstDim(const std::vector<int> &dims) {
  if (dims.empty()) return {};
  return std::vector<int>(dims.begin() + 1, dims.end());
}

int FlatSize(const std::vector<int> &dims) {
  int n = 1;
  for (int d : dims) n *= d;
  return n;
}

std::string KoopaTypeOf(const std::vector<int> &dims) {
  std::string t = "i32";
  for (auto it = dims.rbegin(); it != dims.rend(); ++it) {
    t = "[" + t + ", " + std::to_string(*it) + "]";
  }
  return t;
}

// ------------------------------------------------------------- koopa output --

struct KoopaSym {
  bool is_const = false;
  bool is_global = false;
  bool is_array = false;
  bool is_ptr = false;  // array parameter: the value is already a pointer
  int32_t value = 0;    // constant scalar
  std::string alloc;    // @name (or @argN for pointer parameters)
  std::vector<int> dims;             // array dims; for pointers, pointee dims
  std::vector<int32_t> const_elems;  // flattened constant array
};

class KoopaGen {
 public:
  std::string Run(const Program &p) {
    for (const FuncDef &f : p.funcs) {
      FuncSig sig;
      sig.is_void = f.is_void;
      sig.nparams = static_cast<int>(f.params.size());
      for (const Param &prm : f.params) sig.ptr.push_back(!prm.dims.empty());
      funcs_[f.name] = sig;
      defined_.insert(f.name);
    }
    for (const auto &b : BuiltinTable()) funcs_.insert({b.first, b.second});
    for (const GlobalVar &g : p.globals) {
      if (g.is_const) {
        globals_const_[g.name] = g.init;
        if (!g.dims.empty()) globals_const_arrays_[g.name] = ConstArray{g.resolved_dims, g.init_flat};
      } else {
        globals_var_.insert(g.name);
        if (!g.dims.empty()) global_dims_[g.name] = g.resolved_dims;
      }
    }

    std::ostringstream body;
    for (const FuncDef *f : OrderFunctions(p)) {
      if (!f->is_proto) body << GenFunction(*f);
    }

    std::ostringstream out;
    for (const std::string &d : decls_) out << d << "\n";
    for (const GlobalVar &g : p.globals) {
      if (g.is_const && g.dims.empty()) continue;
      out << "global @" << g.name << " = alloc " << KoopaTypeOf(g.resolved_dims)
          << ", ";
      if (g.dims.empty()) {
        out << (g.has_init ? g.init : 0);
      } else if (!g.has_init) {
        out << "zeroinit";
      } else {
        std::size_t pos = 0;
        out << InitText(g.resolved_dims, g.init_flat, 0, pos);
      }
      out << "\n";
    }
    out << body.str();
    return out.str();
  }

 private:
  static const std::map<std::string, FuncSig> &BuiltinTable() {
    static const std::map<std::string, FuncSig> table = {
        {"putint", {true, 1, {false}}},
        {"putch", {true, 1, {false}}},
        {"getint", {false, 0, {}}},
        {"getch", {false, 0, {}}},
        {"getarray", {false, 1, {true}}},
        {"putarray", {true, 2, {false, true}}},
        {"starttime", {true, 0, {}}},
        {"stoptime", {true, 0, {}}},
    };
    return table;
  }

  std::string InitText(const std::vector<int> &dims, const std::vector<int32_t> &flat,
                       int level, std::size_t &pos) {
    if (level == static_cast<int>(dims.size())) {
      return std::to_string(flat[pos++]);
    }
    std::string out = "{";
    for (int i = 0; i < dims[level]; ++i) {
      if (i) out += ", ";
      out += InitText(dims, flat, level + 1, pos);
    }
    out += "}";
    return out;
  }

  std::string GenFunction(const FuncDef &f) {
    blocks_.clear();
    scopes_.clear();
    used_allocs_.clear();
    entry_allocs_.clear();
    param_stores_.clear();
    loops_.clear();
    next_val_ = 0;
    next_block_ = 0;
    sc_counter_ = 0;
    cur_ = -1;
    cur_func_ = f.name;
    for (const auto &g : globals_var_) used_allocs_.insert(g);
    for (const auto &f2 : funcs_) used_allocs_.insert(f2.first);

    blocks_.push_back(BB{"entry", {}, false});
    cur_ = 0;
    scopes_.emplace_back();

    std::ostringstream sig;
    for (std::size_t i = 0; i < f.params.size(); ++i) {
      const Param &prm = f.params[i];
      if (i) sig << ", ";
      if (prm.dims.empty()) {
        sig << "@arg" << i << ": i32";
        KoopaSym sym;
        sym.alloc = NewAlloc(prm.name);
        scopes_.back()[prm.name] = sym;
        entry_allocs_.push_back(sym.alloc + " = alloc i32");
        param_stores_.push_back("store @arg" + std::to_string(i) + ", " + sym.alloc);
      } else {
        std::vector<int> pointee;
        for (std::size_t k = 1; k < prm.dims.size(); ++k) {
          if (!prm.dims[k]) throw CompileError("array parameter needs inner sizes");
          pointee.push_back(EvalConst(*prm.dims[k]));
        }
        sig << "@arg" << i << ": *" << KoopaTypeOf(pointee);
        KoopaSym sym;
        sym.is_array = true;
        sym.is_ptr = true;
        sym.alloc = "@arg" + std::to_string(i);
        sym.dims = pointee;
        scopes_.back()[prm.name] = sym;
      }
    }

    GenBlock(*f.body, /*new_scope=*/false);
    if (Open()) blocks_[cur_].lines.push_back(f.is_void ? "ret" : "ret 0");

    std::vector<std::string> entry = entry_allocs_;
    entry.insert(entry.end(), param_stores_.begin(), param_stores_.end());
    entry.insert(entry.end(), blocks_[0].lines.begin(), blocks_[0].lines.end());

    std::ostringstream os;
    os << "fun @" << f.name << "(" << sig.str() << ")"
       << (f.is_void ? "" : ": i32") << " {\n";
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
    for (const Stmt &st : b.items) {
      if (!Open()) break;
      GenStmt(st);
    }
    if (new_scope) scopes_.pop_back();
  }

  void GenStmt(const Stmt &st) {
    switch (st.kind) {
      case Stmt::Kind::Decl:
        GenDecl(st);
        return;
      case Stmt::Kind::Assign: {
        std::string ptr;
        if (st.target->kind == Expr::Kind::Var) {
          KoopaSym sym = Lookup(st.target->name);
          if (sym.is_const) {
            throw CompileError("cannot assign to constant '" + st.target->name + "'");
          }
          if (sym.is_array) throw CompileError("cannot assign to an array");
          ptr = sym.alloc;
        } else {
          ptr = GenAddr(*st.target).val;
        }
        const std::string v = GenExpr(*st.expr);
        EmitLine("store " + v + ", " + ptr);
        return;
      }
      case Stmt::Kind::Return: {
        if (st.expr) {
          const std::string v = GenExpr(*st.expr);
          Term("ret " + v);
        } else {
          Term("ret");
        }
        return;
      }
      case Stmt::Kind::ExprStmt:
        if (st.expr) GenExpr(*st.expr);
        return;
      case Stmt::Kind::Block:
        GenBlock(*st.block, /*new_scope=*/true);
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
        const std::string cond = GenExpr(*st.expr);
        const int then_b = NewBlock();
        const int else_b = st.else_stmt ? NewBlock() : -1;
        const int end_b = NewBlock();
        Term("br " + cond + ", " + Ref(then_b) + ", " +
             (else_b >= 0 ? Ref(else_b) : Ref(end_b)));
        Switch(then_b);
        GenStmt(*st.then_stmt);
        if (Open()) Term("jump " + Ref(end_b));
        if (else_b >= 0) {
          Switch(else_b);
          GenStmt(*st.else_stmt);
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
        const std::string cond = GenExpr(*st.expr);
        Term("br " + cond + ", " + Ref(body_b) + ", " + Ref(end_b));
        loops_.push_back({cond_b, end_b});
        Switch(body_b);
        GenStmt(*st.body_stmt);
        loops_.pop_back();
        if (Open()) Term("jump " + Ref(cond_b));
        Switch(end_b);
        return;
      }
    }
  }

  void GenDecl(const Stmt &st) {
    std::vector<int> dims;
    for (const auto &d : st.dims) dims.push_back(EvalConst(*d));

    if (dims.empty()) {
      if (st.is_const) {
        KoopaSym sym;
        sym.is_const = true;
        sym.value = EvalConst(*st.init->expr);
        scopes_.back()[st.name] = sym;
        return;
      }
      KoopaSym sym;
      sym.alloc = NewAlloc(st.name);
      scopes_.back()[st.name] = sym;
      entry_allocs_.push_back(sym.alloc + " = alloc i32");
      if (st.init) {
        const std::string v = GenExpr(*st.init->expr);
        EmitLine("store " + v + ", " + sym.alloc);
      }
      return;
    }

    const int total = FlatSize(dims);
    KoopaSym sym;
    sym.is_array = true;
    sym.dims = dims;
    sym.alloc = NewAlloc(st.name);
    if (st.is_const) {
      sym.is_const = true;
      sym.const_elems.assign(total, 0);
      std::size_t cpos = 0;
      FillConst(*st.init, dims, 0, cpos, sym.const_elems);
    }
    scopes_.back()[st.name] = sym;
    entry_allocs_.push_back(sym.alloc + " = alloc " + KoopaTypeOf(dims));

    if (st.init) {
      std::vector<bool> written(static_cast<std::size_t>(total), false);
      std::size_t pos = 0;
      GenLocalInit(*st.init, dims, 0, pos, sym.alloc, dims, total, written);
      for (int i = 0; i < total; ++i) {
        if (written[static_cast<std::size_t>(i)]) continue;
        EmitLine("store 0, " + ElemPtr(sym.alloc, dims, i));
      }
    }
  }

  void FillConst(const InitVal &iv, const std::vector<int> &dims, int level,
                 std::size_t &pos, std::vector<int32_t> &out) {
    WalkInit(iv, dims, level, pos, out.size(),
             [&](std::size_t i, const Expr &e) { out[i] = EvalConst(e); });
  }

  void GenLocalInit(const InitVal &iv, const std::vector<int> &dims, int level,
                    std::size_t &pos, const std::string &base,
                    const std::vector<int> &full_dims, int total,
                    std::vector<bool> &written) {
    WalkInit(iv, dims, level, pos, static_cast<std::size_t>(total),
             [&](std::size_t i, const Expr &e) {
               const std::string v = GenExpr(e);
               EmitLine("store " + v + ", " + ElemPtr(base, full_dims,
                                                      static_cast<int>(i)));
               written[i] = true;
             });
  }

  // Pointer (in Koopa IR) to element `index` (row-major) of an array.
  std::string ElemPtr(const std::string &base, const std::vector<int> &dims, int index) {
    std::vector<int> idx(dims.size(), 0);
    for (int k = static_cast<int>(dims.size()) - 1; k >= 0; --k) {
      idx[static_cast<std::size_t>(k)] = index % dims[static_cast<std::size_t>(k)];
      index /= dims[static_cast<std::size_t>(k)];
    }
    std::string ptr = base;
    for (std::size_t k = 0; k < dims.size(); ++k) {
      ptr = Emit("getelemptr " + ptr + ", " + std::to_string(idx[k]));
    }
    return ptr;
  }

  struct PtrVal {
    std::string val;
    std::vector<int> dims;  // for arrays: array dims; for pointers: pointee dims
    bool is_ptr = false;    // true == plain pointer (getptr), false == array
  };

  PtrVal GenAddr(const Expr &e) {
    if (e.kind == Expr::Kind::Var) {
      KoopaSym sym = Lookup(e.name);
      if (!sym.is_array) throw CompileError("'" + e.name + "' is not an array");
      return PtrVal{sym.alloc, sym.dims, sym.is_ptr};
    }
    if (e.kind == Expr::Kind::Index) {
      PtrVal base = GenAddr(*e.lhs);
      const std::string idx = GenExpr(*e.rhs);
      if (base.is_ptr) {
        // pointer arithmetic: step by one whole pointee element
        const std::string p = Emit("getptr " + base.val + ", " + idx);
        if (base.dims.empty()) return PtrVal{p, {}, true};
        return PtrVal{p, base.dims, false};  // now points at an array
      }
      if (base.dims.empty()) throw CompileError("too many subscripts");
      const std::vector<int> rest = StripFirstDim(base.dims);
      return PtrVal{Emit("getelemptr " + base.val + ", " + idx), rest, false};
    }
    throw CompileError("invalid array lvalue");
  }

  // Decays an array value to a pointer to its first element.
  std::string Decay(const std::string &val, const std::vector<int> &dims,
                    bool is_ptr) {
    if (is_ptr) return val;       // already a pointer
    if (dims.empty()) return val;
    return Emit("getelemptr " + val + ", 0");
  }

  KoopaSym Lookup(const std::string &name) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
      const auto f = it->find(name);
      if (f != it->end()) return f->second;
    }
    const auto gc = globals_const_.find(name);
    if (gc != globals_const_.end()) {
      KoopaSym sym;
      sym.is_const = true;
      sym.value = gc->second;
      const auto ga = globals_const_arrays_.find(name);
      if (ga != globals_const_arrays_.end()) {
        sym.is_array = true;
        sym.is_global = true;
        sym.alloc = "@" + name;
        sym.dims = ga->second.dims;
        sym.const_elems = ga->second.elems;
      }
      return sym;
    }
    const auto gv = globals_var_.find(name);
    if (gv != globals_var_.end()) {
      KoopaSym sym;
      sym.is_global = true;
      sym.alloc = "@" + name;
      const auto gd = global_dims_.find(name);
      if (gd != global_dims_.end()) {
        sym.is_array = true;
        sym.dims = gd->second;
      }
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
        KoopaSym sym = Lookup(e.name);
        if (!sym.is_const) throw CompileError("'" + e.name + "' is not a constant");
        return sym.value;
      }
      case Expr::Kind::Index: {
        // constant array element, e.g. const int a[3] = {1,2,3}; a[1]
        const Expr *base = e.lhs.get();
        std::vector<int32_t> values;
        std::vector<int> dims;
        std::string name;
        if (base->kind == Expr::Kind::Var) {
          name = base->name;
        } else {
          throw CompileError("unsupported constant array access");
        }
        KoopaSym sym = Lookup(name);
        if (!sym.is_const || !sym.is_array) {
          throw CompileError("'" + name + "' is not a constant array");
        }
        int flat = 0;
        const Expr *cur = &e;
        std::vector<int32_t> idx;
        while (cur->kind == Expr::Kind::Index) {
          idx.push_back(EvalConst(*cur->rhs));
          cur = cur->lhs.get();
        }
        for (std::size_t k = 0; k < idx.size(); ++k) {
          flat = flat * sym.dims[k] + idx[k];
        }
        return sym.const_elems[static_cast<std::size_t>(flat)];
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
        KoopaSym sym = Lookup(e.name);
        if (sym.is_const) {
          if (!sym.is_array) return std::to_string(sym.value);
          return Decay(sym.alloc.empty() ? "@" + e.name : sym.alloc, sym.dims,
                       false);
        }
        if (sym.is_array) return Decay(sym.alloc, sym.dims, sym.is_ptr);
        return Emit("load " + sym.alloc);
      }
      case Expr::Kind::Index: {
        PtrVal p = GenAddr(e);
        if (!p.dims.empty()) {
          // the element is itself an array: decay it to a pointer
          return Decay(p.val, p.dims, p.is_ptr);
        }
        return Emit("load " + p.val);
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
      std::string d = "decl @" + name + "(";
      for (int i = 0; i < f->second.nparams; ++i) {
        if (i) d += ", ";
        const bool is_ptr = i < static_cast<int>(f->second.ptr.size()) &&
                            f->second.ptr[static_cast<std::size_t>(i)];
        d += is_ptr ? "*i32" : "i32";
      }
      d += ")";
      if (!f->second.is_void) d += ": i32";
      decls_.insert(d);
    }
    return f->second;
  }

  std::vector<BB> blocks_;
  std::vector<std::pair<int, int>> loops_;
  std::vector<std::string> entry_allocs_;
  std::vector<std::string> param_stores_;
  std::vector<std::map<std::string, KoopaSym>> scopes_;
  std::set<std::string> used_allocs_;
  std::map<std::string, FuncSig> funcs_;
  std::map<std::string, int32_t> globals_const_;
  std::map<std::string, ConstArray> globals_const_arrays_;
  std::set<std::string> globals_var_;
  std::map<std::string, std::vector<int>> global_dims_;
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
  bool is_array = false;
  bool is_ptr = false;  // array parameter: slot holds a pointer
  int32_t value = 0;
  int offset = 0;             // byte offset from s0
  std::vector<int> dims;      // array dims; for pointers, pointee dims
  std::vector<int32_t> const_elems;
};

class RiscvGen {
 public:
  std::string Run(const Program &p) {
    for (const FuncDef &f : p.funcs) {
      FuncSig sig;
      sig.is_void = f.is_void;
      sig.nparams = static_cast<int>(f.params.size());
      for (const Param &prm : f.params) sig.ptr.push_back(!prm.dims.empty());
      funcs_[f.name] = sig;
    }
    for (const auto &b : BuiltinTable()) funcs_.insert({b.first, b.second});
    for (const GlobalVar &g : p.globals) {
      if (g.is_const) {
        globals_const_[g.name] = g.init;
        if (!g.dims.empty()) globals_const_arrays_[g.name] = ConstArray{g.resolved_dims, g.init_flat};
      } else {
        globals_var_.insert(g.name);
        if (!g.dims.empty()) global_dims_[g.name] = g.resolved_dims;
      }
    }

    std::ostringstream out;
    bool has_data = false;
    for (const GlobalVar &g : p.globals) {
      if (g.is_const && g.dims.empty()) continue;
      if (!has_data) {
        out << "  .data\n";
        has_data = true;
      }
      out << "  .globl " << g.name << "\n";
      out << "  .align 2\n";
      out << g.name << ":\n";
      if (g.dims.empty()) {
        out << "  .word " << (g.has_init ? g.init : 0) << "\n";
      } else {
        const int total = FlatSize(g.resolved_dims);
        int written = 0;
        if (g.has_init) {
          for (int v : g.init_flat) {
            out << "  .word " << v << "\n";
            ++written;
          }
        }
        if (written < total) out << "  .zero " << (total - written) * 4 << "\n";
      }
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
        {"putint", {true, 1, {false}}},
        {"putch", {true, 1, {false}}},
        {"getint", {false, 0, {}}},
        {"getch", {false, 0, {}}},
        {"getarray", {false, 1, {true}}},
        {"putarray", {true, 2, {false, true}}},
        {"starttime", {true, 0, {}}},
        {"stoptime", {true, 0, {}}},
    };
    return table;
  }

  std::string GenFunction(const FuncDef &f) {
    scopes_.clear();
    loops_.clear();
    frame_bytes_ = 0;
    cur_func_ = f.name;
    os_buf_.str("");
    os_buf_.clear();

    scopes_.emplace_back();
    std::vector<int> param_offsets;
    std::vector<bool> param_is_array;
    for (const Param &prm : f.params) {
      RiscvSym sym;
      sym.offset = frame_bytes_;
      frame_bytes_ += 4;
      param_offsets.push_back(sym.offset);
      if (!prm.dims.empty()) {
        sym.is_array = true;
        sym.is_ptr = true;
        for (std::size_t k = 1; k < prm.dims.size(); ++k) {
          if (!prm.dims[k]) throw CompileError("array parameter needs inner sizes");
          sym.dims.push_back(EvalConst(*prm.dims[k]));
        }
        param_is_array.push_back(true);
      } else {
        param_is_array.push_back(false);
      }
      scopes_.back()[prm.name] = sym;
    }

    GenBlock(*f.body, /*new_scope=*/false);
    os_buf_ << "  j .Lret_" << f.name << "\n";

    const int frame = (frame_bytes_ + 15) / 16 * 16;

    std::ostringstream pstore;
    auto emit_lw = [&](const char *rd, int off) {
      if (off >= -2048 && off <= 2047) {
        pstore << "  lw " << rd << ", " << off << "(s0)\n";
      } else {
        pstore << "  li t2, " << off << "\n";
        pstore << "  add t2, s0, t2\n";
        pstore << "  lw " << rd << ", 0(t2)\n";
      }
    };
    auto emit_sw = [&](const char *rs, int off) {
      if (off >= -2048 && off <= 2047) {
        pstore << "  sw " << rs << ", " << off << "(s0)\n";
      } else {
        pstore << "  li t2, " << off << "\n";
        pstore << "  add t2, s0, t2\n";
        pstore << "  sw " << rs << ", 0(t2)\n";
      }
    };
    for (std::size_t i = 0; i < param_offsets.size(); ++i) {
      if (i < 8) {
        const std::string reg = "a" + std::to_string(i);
        emit_sw(reg.c_str(), param_offsets[i]);
      } else {
        emit_lw("t0", 32 + frame + 4 * static_cast<int>(i - 8));
        emit_sw("t0", param_offsets[i]);
      }
    }

    std::ostringstream out;
    out << "  .globl " << f.name << "\n";
    out << f.name << ":\n";
    out << "  addi sp, sp, -32\n";
    out << "  sw ra, 28(sp)\n";
    out << "  sw s0, 24(sp)\n";
    out << "  sw s1, 20(sp)\n";
    if (frame > 0) {
      if (frame <= 2047) {
        out << "  addi sp, sp, -" << frame << "\n";
      } else {
        out << "  li t2, " << frame << "\n";
        out << "  sub sp, sp, t2\n";
      }
    }
    out << "  mv s0, sp\n";
    out << pstore.str();
    out << os_buf_.str();
    out << ".Lret_" << f.name << ":\n";
    out << "  mv sp, s0\n";
    if (frame > 0) {
      if (frame <= 2047) {
        out << "  addi sp, sp, " << frame << "\n";
      } else {
        out << "  li t2, " << frame << "\n";
        out << "  add sp, sp, t2\n";
      }
    }
    out << "  lw s1, 20(sp)\n";
    out << "  lw s0, 24(sp)\n";
    out << "  lw ra, 28(sp)\n";
    out << "  addi sp, sp, 32\n";
    out << "  ret\n";
    return out.str();
  }

  void GenBlock(const Block &b, bool new_scope) {
    if (new_scope) scopes_.emplace_back();
    for (const Stmt &st : b.items) GenStmt(st);
    if (new_scope) scopes_.pop_back();
  }

  void GenStmt(const Stmt &st) {
    switch (st.kind) {
      case Stmt::Kind::Decl:
        GenDecl(st);
        return;
      case Stmt::Kind::Assign: {
        if (st.target->kind == Expr::Kind::Var) {
          RiscvSym sym = Lookup(st.target->name);
          if (sym.is_const) {
            throw CompileError("cannot assign to constant '" + st.target->name + "'");
          }
          if (sym.is_array) throw CompileError("cannot assign to an array");
          GenExpr(*st.expr);
          if (sym.is_global) {
            os_buf_ << "  la t1, " << st.target->name << "\n";
            os_buf_ << "  sw a0, 0(t1)\n";
          } else {
            EmitSw("a0", sym.offset, "s0");
          }
          return;
        }
        GenAddr(*st.target);
        Push();
        GenExpr(*st.expr);
        PopTo("t0");
        os_buf_ << "  sw a0, 0(t0)\n";
        return;
      }
      case Stmt::Kind::Return:
        if (st.expr) GenExpr(*st.expr);
        os_buf_ << "  j .Lret_" << cur_func_ << "\n";
        return;
      case Stmt::Kind::ExprStmt:
        if (st.expr) GenExpr(*st.expr);
        return;
      case Stmt::Kind::Block:
        GenBlock(*st.block, /*new_scope=*/true);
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
        GenExpr(*st.expr);
        if (st.else_stmt) {
          BranchZero(lelse);
          GenStmt(*st.then_stmt);
          os_buf_ << "  j " << lend << "\n";
          os_buf_ << lelse << ":\n";
          GenStmt(*st.else_stmt);
          os_buf_ << lend << ":\n";
        } else {
          BranchZero(lend);
          GenStmt(*st.then_stmt);
          os_buf_ << lend << ":\n";
        }
        return;
      }
      case Stmt::Kind::While: {
        const int id = label_++;
        const std::string lcond = ".Lcond" + std::to_string(id);
        const std::string lend = ".Lend" + std::to_string(id);
        os_buf_ << lcond << ":\n";
        GenExpr(*st.expr);
        BranchZero(lend);
        loops_.push_back({lcond, lend});
        GenStmt(*st.body_stmt);
        loops_.pop_back();
        os_buf_ << "  j " << lcond << "\n";
        os_buf_ << lend << ":\n";
        return;
      }
    }
  }

  void GenDecl(const Stmt &st) {
    std::vector<int> dims;
    for (const auto &d : st.dims) dims.push_back(EvalConst(*d));

    if (dims.empty()) {
      if (st.is_const) {
        RiscvSym sym;
        sym.is_const = true;
        sym.value = EvalConst(*st.init->expr);
        scopes_.back()[st.name] = sym;
        return;
      }
      RiscvSym sym;
      sym.offset = frame_bytes_;
      frame_bytes_ += 4;
      scopes_.back()[st.name] = sym;
      if (st.init) {
        GenExpr(*st.init->expr);
        EmitSw("a0", sym.offset, "s0");
      }
      return;
    }

    const int total = FlatSize(dims);
    RiscvSym sym;
    sym.is_array = true;
    sym.dims = dims;
    sym.offset = frame_bytes_;
    frame_bytes_ += total * 4;
    if (st.is_const) {
      sym.is_const = true;
      sym.const_elems.assign(total, 0);
      std::size_t cpos = 0;
      FillConst(*st.init, dims, 0, cpos, sym.const_elems);
    }
    scopes_.back()[st.name] = sym;

    if (st.init) {
      std::vector<bool> written(static_cast<std::size_t>(total), false);
      std::size_t pos = 0;
      GenLocalInit(*st.init, dims, 0, pos, sym.offset, total, written);
      for (int i = 0; i < total; ++i) {
        if (written[static_cast<std::size_t>(i)]) continue;
        EmitSw("zero", sym.offset + i * 4, "s0");
      }
    }
  }

  void FillConst(const InitVal &iv, const std::vector<int> &dims, int level,
                 std::size_t &pos, std::vector<int32_t> &out) {
    WalkInit(iv, dims, level, pos, out.size(),
             [&](std::size_t i, const Expr &e) { out[i] = EvalConst(e); });
  }

  void GenLocalInit(const InitVal &iv, const std::vector<int> &dims, int level,
                    std::size_t &pos, int base_offset, int total,
                    std::vector<bool> &written) {
    WalkInit(iv, dims, level, pos, static_cast<std::size_t>(total),
             [&](std::size_t i, const Expr &e) {
               GenExpr(e);
               EmitSw("a0", base_offset + static_cast<int>(i) * 4, "s0");
               written[i] = true;
             });
  }

  struct AddrInfo {
    std::vector<int> dims;
    bool is_ptr = false;
  };

  AddrInfo InfoOf(const Expr &e) {
    if (e.kind == Expr::Kind::Var) {
      RiscvSym sym = Lookup(e.name);
      if (!sym.is_array) throw CompileError("'" + e.name + "' is not an array");
      return AddrInfo{sym.dims, sym.is_ptr};
    }
    if (e.kind == Expr::Kind::Index) {
      AddrInfo base = InfoOf(*e.lhs);
      if (base.is_ptr) {
        return base.dims.empty() ? AddrInfo{{}, true} : AddrInfo{base.dims, false};
      }
      return AddrInfo{StripFirstDim(base.dims), false};
    }
    throw CompileError("invalid array expression");
  }

  // Computes the address of an array element into a0.
  void GenAddr(const Expr &e) {
    if (e.kind == Expr::Kind::Var) {
      RiscvSym sym = Lookup(e.name);
      if (!sym.is_array) throw CompileError("'" + e.name + "' is not an array");
      if (sym.is_ptr) {
        EmitLw("a0", sym.offset, "s0");
      } else if (sym.is_global) {
        os_buf_ << "  la a0, " << e.name << "\n";
      } else {
        EmitAddImm("a0", "s0", sym.offset);
      }
      return;
    }
    if (e.kind == Expr::Kind::Index) {
      const AddrInfo base = InfoOf(*e.lhs);
      int stride;
      if (base.is_ptr) {
        stride = 4 * FlatSize(base.dims);   // pointer arithmetic
      } else {
        stride = 4 * FlatSize(StripFirstDim(base.dims));
      }
      GenAddr(*e.lhs);
      Push();
      GenExpr(*e.rhs);
      PopTo("t0");
      if (stride != 1) {
        os_buf_ << "  li t1, " << stride << "\n";
        os_buf_ << "  mul a0, a0, t1\n";
      }
      os_buf_ << "  add a0, t0, a0\n";
      return;
    }
    throw CompileError("invalid array lvalue");
  }

  RiscvSym Lookup(const std::string &name) const {
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
      const auto f = it->find(name);
      if (f != it->end()) return f->second;
    }
    const auto gc = globals_const_.find(name);
    if (gc != globals_const_.end()) {
      RiscvSym sym;
      sym.is_const = true;
      sym.value = gc->second;
      const auto ga = globals_const_arrays_.find(name);
      if (ga != globals_const_arrays_.end()) {
        sym.is_array = true;
        sym.is_global = true;
        sym.dims = ga->second.dims;
        sym.const_elems = ga->second.elems;
      }
      return sym;
    }
    const auto gv = globals_var_.find(name);
    if (gv != globals_var_.end()) {
      RiscvSym sym;
      sym.is_global = true;
      const auto gd = global_dims_.find(name);
      if (gd != global_dims_.end()) {
        sym.is_array = true;
        sym.dims = gd->second;
      }
      return sym;
    }
    throw CompileError("undefined variable '" + name + "'");
  }

  int32_t EvalConst(const Expr &e) const {
    switch (e.kind) {
      case Expr::Kind::Num:
        return e.value;
      case Expr::Kind::Var: {
        RiscvSym sym = Lookup(e.name);
        if (!sym.is_const) throw CompileError("'" + e.name + "' is not a constant");
        return sym.value;
      }
      case Expr::Kind::Index: {
        const Expr *base = e.lhs.get();
        if (base->kind != Expr::Kind::Var) {
          throw CompileError("unsupported constant array access");
        }
        RiscvSym sym = Lookup(base->name);
        if (!sym.is_const || !sym.is_array) {
          throw CompileError("'" + base->name + "' is not a constant array");
        }
        int flat = 0;
        std::vector<int32_t> idx;
        const Expr *cur = &e;
        while (cur->kind == Expr::Kind::Index) {
          idx.push_back(EvalConst(*cur->rhs));
          cur = cur->lhs.get();
        }
        for (std::size_t k = 0; k < idx.size(); ++k) {
          flat = flat * sym.dims[k] + idx[k];
        }
        return sym.const_elems[static_cast<std::size_t>(flat)];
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
    if (is_and) BranchZero(lshort); else BranchNonZero(lshort);
    GenExpr(*e.rhs);
    os_buf_ << "  snez a0, a0\n";
    os_buf_ << "  j " << lend << "\n";
    os_buf_ << lshort << ":\n";
    os_buf_ << "  li a0, " << (is_and ? 0 : 1) << "\n";
    os_buf_ << lend << ":\n";
  }

  static bool FitsImm(int v) { return v >= -2048 && v <= 2047; }

  // Conditional branches (beqz/bnez) only reach +/-4KB.  Invert the condition
  // to a nearby label and use an unconditional j ( +/-1MB) for the long hop so
  // large functions assemble correctly.
  void BranchZero(const std::string &target) {
    const std::string inv = ".Linv" + std::to_string(label_++);
    os_buf_ << "  bnez a0, " << inv << "\n";
    os_buf_ << "  j " << target << "\n";
    os_buf_ << inv << ":\n";
  }
  void BranchNonZero(const std::string &target) {
    const std::string inv = ".Linv" + std::to_string(label_++);
    os_buf_ << "  beqz a0, " << inv << "\n";
    os_buf_ << "  j " << target << "\n";
    os_buf_ << inv << ":\n";
  }

  void EmitAddImm(const char *rd, const char *rs, int imm) {
    if (FitsImm(imm)) {
      os_buf_ << "  addi " << rd << ", " << rs << ", " << imm << "\n";
    } else {
      os_buf_ << "  li t2, " << imm << "\n";
      os_buf_ << "  add " << rd << ", " << rs << ", t2\n";
    }
  }

  void EmitLw(const char *rd, int off, const char *base) {
    if (FitsImm(off)) {
      os_buf_ << "  lw " << rd << ", " << off << "(" << base << ")\n";
    } else {
      os_buf_ << "  li t2, " << off << "\n";
      os_buf_ << "  add t2, " << base << ", t2\n";
      os_buf_ << "  lw " << rd << ", 0(t2)\n";
    }
  }

  void EmitSw(const char *rs, int off, const char *base) {
    if (FitsImm(off)) {
      os_buf_ << "  sw " << rs << ", " << off << "(" << base << ")\n";
    } else {
      os_buf_ << "  li t2, " << off << "\n";
      os_buf_ << "  add t2, " << base << ", t2\n";
      os_buf_ << "  sw " << rs << ", 0(t2)\n";
    }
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
        RiscvSym sym = Lookup(e.name);
        if (sym.is_array) {
          GenAddr(e);  // decay to pointer
          return;
        }
        if (sym.is_const) {
          os_buf_ << "  li a0, " << sym.value << "\n";
        } else if (sym.is_global) {
          os_buf_ << "  la t1, " << e.name << "\n";
          os_buf_ << "  lw a0, 0(t1)\n";
        } else {
          EmitLw("a0", sym.offset, "s0");
        }
        return;
      }
      case Expr::Kind::Index: {
        const AddrInfo base = InfoOf(*e.lhs);
        // the element is an array (and therefore decays) when the pointee type
        // still has dimensions left
        const bool elem_is_array =
            base.is_ptr ? !base.dims.empty() : !StripFirstDim(base.dims).empty();
        GenAddr(e);
        if (!elem_is_array) os_buf_ << "  lw a0, 0(a0)\n";
        return;
      }
      case Expr::Kind::Call: {
        const int n = static_cast<int>(e.args.size());
        const int nreg = n < 8 ? n : 8;
        const int nstack = n - nreg;

        // Align sp to 16 and stash the adjustment in a reserved 16-byte block.
        // It must survive nested calls inside the arguments, so it cannot live
        // in a register (s1 would be clobbered by an inner call).
        os_buf_ << "  andi t0, sp, 15\n";
        os_buf_ << "  sub sp, sp, t0\n";
        os_buf_ << "  addi sp, sp, -16\n";
        os_buf_ << "  sw t0, 12(sp)\n";

        for (int i = 0; i < nreg; ++i) {
          GenExpr(*e.args[i]);
          Push();
        }
        for (int i = n - 1; i >= nreg; --i) {
          GenExpr(*e.args[i]);
          Push();
        }
        for (int i = 0; i < nreg; ++i) {
          const int off = nstack * 4 + (nreg - 1 - i) * 4;
          os_buf_ << "  lw a" << i << ", " << off << "(sp)\n";
        }
        os_buf_ << "  call " << e.name << "\n";
        if (n > 0) os_buf_ << "  addi sp, sp, " << n * 4 << "\n";
        os_buf_ << "  lw t0, 12(sp)\n";
        os_buf_ << "  addi sp, sp, 16\n";
        os_buf_ << "  add sp, sp, t0\n";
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
  std::map<std::string, ConstArray> globals_const_arrays_;
  std::map<std::string, std::vector<int>> global_dims_;
  std::set<std::string> globals_var_;
  std::ostringstream os_buf_;
  std::string cur_func_;
  int frame_bytes_ = 0;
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
    std::string key = e.what();
    const auto at_line = key.find(" at line");
    if (at_line != std::string::npos) key = key.substr(0, at_line);
    int code = 99;
    struct Entry { const char *prefix; int code; };
    static const Entry kTable[] = {
        {"undefined variable", 2},        {"global initialiser", 3},
        {"scalar ", 4},                   {"too many braces", 5},
        {"cannot assign to constant", 6}, {"cannot assign to an array", 7},
        {"global array", 8},              {"array parameter needs", 9},
        {"call to undefined function", 10}, {"invalid assignment target", 11},
        {"too many subscripts", 12},      {"invalid array lvalue", 13},
        {"unsupported constant array", 14}, {"'", 15},
        {"cannot infer array size", 16},  {"array initialiser must", 17},
        {"unexpected character", 18},     {"expected ", 19},
        {"unexpected end of input", 20},  {"only ", 21},
    };
    for (const Entry &en : kTable) {
      if (key.rfind(en.prefix, 0) == 0) {
        code = en.code;
        break;
      }
    }
    return code;
  }
  return 0;
}
