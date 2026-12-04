// Ink Claim: an original territory game for the Arduboy (MIT licensed).
//
// Walk out from your land across the open paper, leaving a wet trail; get
// back to land and everything the trail cut off, with no drifter in it,
// becomes yours. A drifter touching the trail before you are back costs a
// life. Claim 75% of the paper to clear the level.
//
// As an Arduboy sketch: put the three includes below at the top instead of
// ArduboyCompat.h.
//   #include <Arduboy2.h>
//   #include <Arduboy2Beep.h>
//   #include <EEPROM.h>

Arduboy2 arduboy;
BeepPin1 beep;

// The paper: 56 x 30 cells of 2 x 2 pixels, two bits a cell.
const uint8_t GW = 56, GH = 30, CELL = 2, TOP = 2;
const uint16_t INTERIOR = (GW - 2) * (GH - 2);
enum : uint8_t { EMPTY, LAND, TRAIL, REACHED };
uint8_t grid[GW * GH / 4];

uint8_t cellAt(int8_t x, int8_t y) {
  if (x < 0 || y < 0 || x >= GW || y >= GH) return LAND;
  const uint16_t i = uint16_t(y) * GW + x;
  return (grid[i >> 2] >> ((i & 3) * 2)) & 3;
}
void setCell(int8_t x, int8_t y, uint8_t v) {
  const uint16_t i = uint16_t(y) * GW + x;
  const uint8_t shift = (i & 3) * 2;
  grid[i >> 2] = (grid[i >> 2] & ~(3 << shift)) | (v << shift);
}

struct Drifter { int8_t x, y, dx, dy; };
const uint8_t MAX_DRIFTERS = 6;
Drifter drifters[MAX_DRIFTERS];
uint8_t drifterCount;

enum : uint8_t { TITLE, PLAY, HIT, CLEARED, OVER };
uint8_t state = TITLE;
uint8_t level, lives, pause;
int8_t px, py;
bool trailing;
uint16_t claimed;      // interior cells that are land
uint16_t score, best;

const int BEST_ADDRESS = EEPROM_STORAGE_SPACE_START + 64;

void loadBest() {
  best = 0;
  if (EEPROM.read(BEST_ADDRESS) == 'I' && EEPROM.read(BEST_ADDRESS + 1) == 'C')
    best = EEPROM.read(BEST_ADDRESS + 2) | (uint16_t(EEPROM.read(BEST_ADDRESS + 3)) << 8);
}
void saveBest() {
  EEPROM.update(BEST_ADDRESS, 'I');
  EEPROM.update(BEST_ADDRESS + 1, 'C');
  EEPROM.update(BEST_ADDRESS + 2, best & 0xFF);
  EEPROM.update(BEST_ADDRESS + 3, best >> 8);
}

uint8_t percent() { return uint8_t(uint32_t(claimed) * 100 / INTERIOR); }

void startLevel() {
  for (int8_t y = 0; y < GH; ++y)
    for (int8_t x = 0; x < GW; ++x)
      setCell(x, y, (x == 0 || y == 0 || x == GW - 1 || y == GH - 1) ? LAND : EMPTY);
  claimed = 0;
  drifterCount = level + 1 > MAX_DRIFTERS ? MAX_DRIFTERS : level + 1;
  for (uint8_t i = 0; i < drifterCount; ++i) {
    drifters[i].x = 8 + random(GW - 16);
    drifters[i].y = 6 + random(GH - 12);
    drifters[i].dx = random(2) ? 1 : -1;
    drifters[i].dy = random(2) ? 1 : -1;
  }
  px = GW / 2; py = 0;
  trailing = false;
}

void startGame() {
  level = 1; lives = 3; score = 0;
  startLevel();
  state = PLAY;
}

// The trail reached land. Paper a drifter can still reach stays open; the
// rest, and the trail, become land. No stack: reachability spreads in
// sweeps over the grid until a sweep changes nothing.
void claim() {
  for (uint8_t i = 0; i < drifterCount; ++i) setCell(drifters[i].x, drifters[i].y, REACHED);
  bool changed = true;
  while (changed) {
    changed = false;
    for (int8_t y = 1; y < GH - 1; ++y)
      for (int8_t x = 1; x < GW - 1; ++x)
        if (cellAt(x, y) == EMPTY && (cellAt(x - 1, y) == REACHED || cellAt(x, y - 1) == REACHED)) {
          setCell(x, y, REACHED); changed = true;
        }
    for (int8_t y = GH - 2; y > 0; --y)
      for (int8_t x = GW - 2; x > 0; --x)
        if (cellAt(x, y) == EMPTY && (cellAt(x + 1, y) == REACHED || cellAt(x, y + 1) == REACHED)) {
          setCell(x, y, REACHED); changed = true;
        }
  }
  uint16_t gained = 0;
  for (int8_t y = 1; y < GH - 1; ++y)
    for (int8_t x = 1; x < GW - 1; ++x) {
      const uint8_t c = cellAt(x, y);
      if (c == REACHED) setCell(x, y, EMPTY);
      else if (c != LAND) { setCell(x, y, LAND); ++gained; }
    }
  claimed += gained;
  const uint16_t points = gained * level;
  score = score > 65535 - points ? 65535 : score + points;
  trailing = false;
  beep.tone(beep.freq(660 + gained), 6);
  if (percent() >= 75) {
    score = score > 65535 - 250 ? 65535 : score + 250;
    state = CLEARED; pause = 120;
    beep.tone(beep.freq(988), 20);
  }
}

void loseLife() {
  for (int8_t y = 1; y < GH - 1; ++y)
    for (int8_t x = 1; x < GW - 1; ++x)
      if (cellAt(x, y) == TRAIL) setCell(x, y, EMPTY);
  trailing = false;
  --lives;
  state = HIT; pause = 60;
  beep.tone(beep.freq(110), 30);
}

void movePlayer() {
  int8_t dx = 0, dy = 0;
  if (arduboy.pressed(LEFT_BUTTON)) dx = -1;
  else if (arduboy.pressed(RIGHT_BUTTON)) dx = 1;
  else if (arduboy.pressed(UP_BUTTON)) dy = -1;
  else if (arduboy.pressed(DOWN_BUTTON)) dy = 1;
  if (!dx && !dy) return;
  const int8_t nx = px + dx, ny = py + dy;
  if (nx < 0 || ny < 0 || nx >= GW || ny >= GH) return;
  const uint8_t target = cellAt(nx, ny);
  if (target == TRAIL) return;  // no crossing your own wet trail
  px = nx; py = ny;
  if (target == EMPTY) { setCell(px, py, TRAIL); trailing = true; }
  else if (trailing) claim();
}

void moveDrifters() {
  for (uint8_t i = 0; i < drifterCount; ++i) {
    Drifter& d = drifters[i];
    const bool wallX = cellAt(d.x + d.dx, d.y) == LAND, wallY = cellAt(d.x, d.y + d.dy) == LAND;
    if (wallX) d.dx = -d.dx;
    if (wallY) d.dy = -d.dy;
    if (!wallX && !wallY && cellAt(d.x + d.dx, d.y + d.dy) == LAND) { d.dx = -d.dx; d.dy = -d.dy; }
    if (cellAt(d.x + d.dx, d.y + d.dy) == LAND) continue;  // boxed in: wait
    d.x += d.dx; d.y += d.dy;
    if (cellAt(d.x, d.y) == TRAIL) { loseLife(); return; }
  }
}

void printNumber(uint8_t x, uint8_t y, uint16_t n) {
  arduboy.setCursor(x, y);
  arduboy.print(n);
}

void drawPaper() {
  for (int8_t y = 0; y < GH; ++y)
    for (int8_t x = 0; x < GW; ++x) {
      const uint8_t c = cellAt(x, y);
      const uint8_t sx = x * CELL, sy = TOP + y * CELL;
      if (c == LAND) arduboy.fillRect(sx, sy, CELL, CELL, WHITE);
      else if (c == TRAIL) arduboy.drawPixel(sx + ((x ^ y) & 1), sy, WHITE);
    }
  for (uint8_t i = 0; i < drifterCount; ++i) {
    const int16_t cx = drifters[i].x * CELL, cy = TOP + drifters[i].y * CELL;
    arduboy.drawLine(cx - 1, cy - 1, cx + 2, cy + 2, WHITE);
    arduboy.drawLine(cx - 1, cy + 2, cx + 2, cy - 1, WHITE);
  }
  // You: a box, dark on land and outlined on open paper.
  const int16_t x = px * CELL - 1, y = TOP + py * CELL - 1;
  if (state != HIT || (pause & 4)) {
    arduboy.fillRect(x, y, 4, 4, BLACK);
    if (cellAt(px, py) != LAND) arduboy.drawRect(x, y, 4, 4, WHITE);
    arduboy.fillRect(x + 1, y + 1, 2, 2, WHITE);
  }
  // Level, percent claimed and lives, down the right-hand side.
  arduboy.setCursor(116, 0);
  arduboy.print(F("L"));
  arduboy.print(level > 9 ? 9 : level);
  printNumber(116, 14, percent());
  arduboy.setCursor(119, 23);
  arduboy.print(F("%"));
  for (uint8_t i = 0; i < lives; ++i) arduboy.fillRect(119, 38 + i * 7, 5, 5, WHITE);
}

void drawTitle() {
  arduboy.setTextSize(2);
  arduboy.setCursor(10, 4);
  arduboy.print(F("INK CLAIM"));
  arduboy.setTextSize(1);
  arduboy.setCursor(13, 26);
  arduboy.print(F("Fence off 75% of"));
  arduboy.setCursor(13, 35);
  arduboy.print(F("the paper."));
  arduboy.setCursor(13, 47);
  arduboy.print(F("A: start"));
  arduboy.setCursor(13, 56);
  arduboy.print(F("Best "));
  arduboy.print(best);
}

void drawBanner(const __FlashStringHelper* text) {
  arduboy.fillRect(14, 20, 84, 26, BLACK);
  arduboy.drawRect(14, 20, 84, 26, WHITE);
  arduboy.setCursor(20, 24);
  arduboy.print(text);
  arduboy.setCursor(20, 35);
  arduboy.print(F("Score "));
  arduboy.print(score);
}

void setup() {
  arduboy.begin();
  arduboy.setFrameRate(60);
  arduboy.initRandomSeed();
  beep.begin();
  loadBest();
  state = TITLE;
}

void loop() {
  if (!arduboy.nextFrame()) return;
  arduboy.pollButtons();
  beep.timer();
  arduboy.clear();

  switch (state) {
    case TITLE:
      drawTitle();
      if (arduboy.justPressed(A_BUTTON) || arduboy.justPressed(B_BUTTON)) startGame();
      break;
    case PLAY: {
      if (arduboy.everyXFrames(3)) movePlayer();
      const uint8_t period = level >= 7 ? 2 : 5 - (level - 1) / 2;
      if (state == PLAY && arduboy.everyXFrames(period)) moveDrifters();
      drawPaper();
      break;
    }
    case HIT:
      drawPaper();
      if (--pause == 0) {
        if (lives == 0) {
          if (score > best) { best = score; saveBest(); }
          state = OVER;
        } else { px = GW / 2; py = 0; state = PLAY; }
      }
      break;
    case CLEARED:
      drawPaper();
      drawBanner(F("Level clear!"));
      if (--pause == 0) { ++level; startLevel(); state = PLAY; }
      break;
    case OVER:
      drawPaper();
      drawBanner(F("Game over"));
      if (arduboy.justPressed(A_BUTTON) || arduboy.justPressed(B_BUTTON)) state = TITLE;
      break;
  }
  arduboy.display();
}
