int main() {
  int i = 0;
  int s = 0;
  while (1) {              // Lv7: while + break
    if (i >= 10) break;    // Lv6: if
    i = i + 1;
    if (i % 2 == 0) continue;  // Lv7: continue
    if (i > 8) s = s + 10;
    else s = s + i;
  }
  return s;                // 1+3+5+7+10 = 26
}
