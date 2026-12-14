#include <SPI.h>
#include <Wire.h>
#include <WiFi.h>
#include <Preferences.h>
#include <WebServer.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <Fonts/FreeMono9pt7b.h>
#include <Fonts/FreeMono12pt7b.h>
#include <Fonts/FreeMonoBold9pt7b.h>
#include <Fonts/FreeMonoBold12pt7b.h>
#include <U8g2_for_Adafruit_GFX.h>

// ================= 1. 统一引脚定义 (微雪 ESP32-C6-LCD-1.3 板载屏) =================
// 屏幕是板载的，内部固定连接到以下 GPIO，不需要飞线。
// 依据微雪 ESP32-C6-LCD-1.3 原理图（LCD-240x240）：
//   LCD_MOSI=GPIO6  LCD_SCL=GPIO7  LCD_CS=GPIO14
//   LCD_DC=GPIO15   LCD_RST=GPIO21  BL=GPIO22（经 Q1 控制，高电平点亮）
// ST7789 只写屏幕，不需要 MISO；GPIO12/13 是 USB D-/D+。
#define PIN_TFT_SCLK    7   // LCD:SCL  -> GPIO7
#define PIN_TFT_MOSI    6   // LCD:SDA  -> GPIO6
#define PIN_TFT_CS     14   // LCD:CS   -> GPIO14
#define PIN_TFT_DC     15   // LCD:DC   -> GPIO15
#define PIN_TFT_RST    21   // LCD:RES  -> GPIO21
#define PIN_TFT_MISO   -1   // ST7789 不需要 MISO
#define PIN_TFT_BL     22   // LCD:BL   -> GPIO22（板载 MOS 管，高电平亮）
#define PIN_BOOT_BTN    9   // 板载 BOOT 按键

// ST7789 SPI 时钟。40MHz 时一帧要分很多次 DMA，容易看到刷新闪烁；
// 60MHz 在微雪这块板载屏上稳定，整帧写入时间更短、观感更稳。
// 如果个别屏幕出现花点，可降回 40000000。
#define TFT_SPI_HZ   60000000

// 开机红/绿/蓝各闪 250ms，用于确认屏幕接线正常。
// 确认无误后可改成 0，开机直接进入鱼缸。
#define TFT_SELF_TEST   0

// 默认直连 Wi-Fi；连接失败后再进入 FishTank-C6 热点配网。
#define DEFAULT_WIFI_SSID "223101"
#define DEFAULT_WIFI_PASS "caoyanming"
#define PROVISION_AP_SSID "FishTank-C6"
#define PROVISION_AP_PASS "12345678"

// ================= 2. 屏幕与物理参数 (1.3寸 ST7789 240x240) =================
#define SCREEN_W      240
#define SCREEN_H      240
#define MAX_BUBBLES    24
#define MAX_FOOD       30
#define MAX_WIGGLE      6

#define FISH_CHAR_W     14   // FreeMonoBold12pt7b 等宽步进
#define FISH_BASELINE   15   // 字符基线相对精灵顶部偏移
#define FISH_SPRITE_W   98   // ASCII 字符小鱼绘制宽度（7 字符 × 14px）
#define FISH_SPRITE_H   22   // 粗体字形高度（含上下摆动余量）
#define FISH2_CHAR_W     9   // FreeMonoBold9pt7b 等宽步进（橙色小鱼，紧凑排布）
#define FISH2_BASELINE  12   // 9pt 字形基线
#define FISH2_SPRITE_W  63   // 7 字符 × 9px
#define FISH2_SPRITE_H  18
// 两条鱼按 9:10 缩放 = 原尺寸 90%，即在之前 60% 基础上再放大 50%
#define FISH_SCALE_NUM   9
#define FISH_SCALE_DEN  10
#define FISH_SCALE_LEN(v) (((v) * FISH_SCALE_NUM + FISH_SCALE_DEN / 2) / FISH_SCALE_DEN)
#define FISH_WIGGLE_S   FISH_SCALE_LEN(MAX_WIGGLE)
#define FISH_WIGGLE_OFF ((MAX_WIGGLE * FISH_SCALE_NUM) / FISH_SCALE_DEN)
#define FISH_SPRITE_W_S FISH_SCALE_LEN(FISH_SPRITE_W)
#define FISH_SPRITE_H_S FISH_SCALE_LEN(FISH_SPRITE_H)
#define FISH2_SPRITE_W_S FISH_SCALE_LEN(FISH2_SPRITE_W)
#define FISH2_SPRITE_H_S FISH_SCALE_LEN(FISH2_SPRITE_H)
#define FISH_CANVAS_W 126
#define FISH_CANVAS_H  44
#define FISH_KEY_COLOR 0xF81F  // 洋红键色：透明背景，不写入屏幕（分光棱镜用）

#define FOOD_SRC_W      16   // 9pt 鱼食源画布宽
#define FOOD_SRC_H      16   // 9pt 鱼食源画布高
#define FOOD_GLYPH_W     8   // 缩小 50% 后的鱼食画布宽
#define FOOD_GLYPH_H     8   // 缩小 50% 后的鱼食画布高
#define FOOD_BASELINE   11   // 9pt 字形基线
#define FOOD_GLYPH_CELL 12   // 9pt 等宽单元格宽度

#define MIN_SWIM_Y     20
#define MAX_SWIM_Y    204

// 两条鱼整体游速再降低 20%（在原有速度基础上统一乘 0.8）
#define FISH_SPEED_SCALE    0.80f

#define NORMAL_MAX_VX       0.74f  // 正常巡游水平速度（已降速30%）
#define ENTER_SLOW_VX       (0.49f * FISH_SPEED_SCALE)  // 点击“放入”时缓缓游入屏幕的速度
#define SPRINT_MAX_VX       2.16f  // 远距离冲刺赶往食物的速度（已降速30%）
#define EAT_SLOW_VX         0.59f  // 抵达食物跟前慢吃的速度（已降速30%）
#define BUBBLE_FLOAT_SPEED  0.63f  // 泡泡基准上浮速度（已降速30%）

Adafruit_ST7789 tft = Adafruit_ST7789(&SPI, PIN_TFT_CS, PIN_TFT_DC, PIN_TFT_RST);

// 保留原项目的 ILI9341 颜色名，底层改为 ST77XX 调色板，减少绘图代码改动。
#define ILI9341_BLACK    ST77XX_BLACK
#define ILI9341_WHITE    ST77XX_WHITE
#define ILI9341_RED      ST77XX_RED
#define ILI9341_GREEN    ST77XX_GREEN
#define ILI9341_BLUE     ST77XX_BLUE
#define ILI9341_CYAN     ST77XX_CYAN
#define ILI9341_YELLOW   ST77XX_YELLOW
#define ILI9341_ORANGE   ST77XX_ORANGE
#define ILI9341_NAVY     ST77XX_NAVY
#ifndef ST77XX_DARKGREY
#define ST77XX_DARKGREY  0x7BEF
#endif
#define ILI9341_DARKGREY ST77XX_DARKGREY
GFXcanvas16 fishCanvasBlue(FISH_CANVAS_W, FISH_CANVAS_H);
GFXcanvas16 fishCanvasOrange(FISH_CANVAS_W, FISH_CANVAS_H);
GFXcanvas16* fishCanvases[2] = {&fishCanvasBlue, &fishCanvasOrange};
GFXcanvas16 fishSourceCanvas(FISH_CANVAS_W, FISH_CANVAS_H);  // 全尺寸临时画布
GFXcanvas16 glyphCanvas(24, 24);  // 通用透明字符小画布（水草/鱼食复用）
GFXcanvas16 boldGlyphCanvas(24, 24);  // 粗体透明字符小画布（水草用）
GFXcanvas16 regularGlyphCanvas(24, 24); // 常规字重小画布（泡泡/鱼食用）
GFXcanvas16 foodGlyphCanvas(FOOD_SRC_W, FOOD_SRC_H); // 9pt 小鱼食源画布
GFXcanvas16 foodSmallCanvas(FOOD_GLYPH_W, FOOD_GLYPH_H); // 缩小后的鱼食画布
GFXcanvas16 bubbleGlyphSmall(8, 8);   // 泡泡：常规 o 缩小版
GFXcanvas16 bubbleGlyphMed(11, 11);   // 泡泡：常规 o 中号
GFXcanvas16 bubbleGlyphLarge(14, 14); // 泡泡：常规 o 大号
GFXcanvas16 bannerCanvas(SCREEN_W, 18); // 顶部状态文字离屏画布（透明键色）

// 脏矩形离屏合成：先在小画布里画好完整画面，再一次性写屏，避免擦除黑帧闪烁
#define RECT_CANVAS_W 96
#define RECT_CANVAS_H 96
#define MAX_DIRTY_RECTS 96
GFXcanvas16 rectCanvas(RECT_CANVAS_W, RECT_CANVAS_H);
struct DirtyRect { int16_t x, y, w, h; };
DirtyRect dirtyRects[MAX_DIRTY_RECTS];
int dirtyCount = 0;
bool dirtyOverflow = false;
bool bannerDirty = false;
bool fishSpriteValid[2] = {false, false};
int fishScaledW[2] = {0, 0};
int fishScaledH[2] = {0, 0};
int fishNx[2] = {0, 0};
int fishNy[2] = {0, 0};

U8G2_FOR_ADAFRUIT_GFX u8g2Tft;
U8G2_FOR_ADAFRUIT_GFX u8g2Banner;

WebServer server(80);
Preferences wifiPrefs;

// ================= 3. Wi-Fi 配网状态 =================
enum WifiSetupState {
  WIFI_SETUP_AP,        // 已开启 FishTank-C6 热点，等待网页提交 Wi-Fi
  WIFI_SETUP_CONNECTING,
  WIFI_SETUP_READY
};

WifiSetupState wifiSetupState = WIFI_SETUP_AP;
bool provisioningMode = false;
bool webServerStarted = false;
bool fishTankStarted = false;
bool apShutdownPending = false;
unsigned long apShutdownAt = 0;
bool apRadioActive = false;

String savedSSID = "";
String savedPassword = "";
bool hasSavedWifi = false;
unsigned long wifiLostAt = 0;

String statusBanner = "";
unsigned long bannerUntil = 0;
bool bannerCleared = true;

void setupWebServer();
void startFishTank();

// ================= 4. 小鱼跨屏位置状态机 =================
enum FishLocation {
  LOC_TFT,            // 在 1.3 寸硬件屏幕中自由游动
  LOC_EXITING_TFT,    // 收到“召回”指令，正在向硬件屏幕边缘游出
  LOC_WEB,            // 已召回，正在手机 Web 网页鱼缸中游动
  LOC_ENTERING_TFT    // 收到“放入”指令，正在从硬件屏幕边缘缓缓游入
};

struct Fish {
  float x, y;
  float vx, vy;
  float targetY;
  int prevX, prevY;
  int dir;                      // 1 = 向右, -1 = 向左
  uint16_t color;
  const char* artRight;
  const char* artLeft;
  const char* openRight;
  const char* openLeft;
  unsigned long nextBubbleTime;
  int bubblesLeftInBurst;
  unsigned long nextWanderTime;
  unsigned long chewUntil;
  unsigned long turnCooldown;
  float searchPhase;
  bool wasChasing;
  FishLocation loc;
  const GFXfont* font;
  int cellW;
  int baseline;
  int spriteW;
  int spriteH;
};

struct Bubble {
  float x, y;
  int prevX, prevY;
  float vy;
  uint8_t radius;
  float phase;
  bool active;
};

struct Food {
  float x, y;
  int prevX, prevY;
  float vy;
  char symbol;
  uint16_t color;
  uint8_t textSize;
  bool active;
};

Fish fish = {
  30.0f, 100.0f, 0.71f, 0.0f, 100.0f, 30, 100, 1,
  ILI9341_CYAN, "><(((o>", "<o)))><", "><(((o<", ">o)))><",
  800, 0, 2500, 0, 0, 0.0f, false, LOC_TFT,
  &FreeMonoBold12pt7b, FISH_CHAR_W, FISH_BASELINE, FISH_SPRITE_W_S, FISH_SPRITE_H_S
};

Fish orangeFish = {
  165.0f, 150.0f, 0.68f, 0.0f, 150.0f, 165, 150, -1,
  ILI9341_ORANGE, "><(((o>", "<o)))><", "><(((o<", ">o)))><",
  1600, 0, 3300, 0, 0, 0.0f, false, LOC_TFT,
  &FreeMonoBold9pt7b, FISH2_CHAR_W, FISH2_BASELINE, FISH2_SPRITE_W_S, FISH2_SPRITE_H_S
};

Fish* fishList[2] = {&fish, &orangeFish};

Bubble bubbles[MAX_BUBBLES];
Food foods[MAX_FOOD];
int prevSway[2][3] = {{0, 0, 0}, {0, 0, 0}};
unsigned long lastFeedTime = 0;

void drawUtf8Text(const String &text, int x, int y, uint16_t color,
                  const uint8_t *font = u8g2_font_wqy12_t_gb2312);

// ================= 5. 屏幕顶部状态横幅（12秒后自动清除恢复纯黑） =================
void renderBannerCanvas() {
  bannerCanvas.fillScreen(FISH_KEY_COLOR);
  u8g2Banner.setFont(u8g2_font_wqy12_t_gb2312);
  u8g2Banner.setFontMode(1);
  u8g2Banner.setForegroundColor(ILI9341_CYAN);
  u8g2Banner.setBackgroundColor(FISH_KEY_COLOR);
  u8g2Banner.setCursor(6, 1 + u8g2Banner.getFontAscent());
  u8g2Banner.print(statusBanner);
}

void showBanner(const String& msg, unsigned long durationMs = 12000) {
  statusBanner = msg;
  bannerUntil = millis() + durationMs;
  bannerCleared = false;
  bannerDirty = true;
  renderBannerCanvas();
  // 配网/连接阶段还没有启动鱼缸合成，直接写屏显示
  if (!fishTankStarted) {
    tft.fillRect(0, 0, SCREEN_W, 18, ILI9341_BLACK);
    drawUtf8Text(statusBanner, 6, 1, ILI9341_CYAN, u8g2_font_wqy12_t_gb2312);
  }
}

void updateBanner(unsigned long now) {
  if (!bannerCleared && now > bannerUntil) {
    bannerCleared = true;
    bannerDirty = true;
  }
}

void addDirtyRect(int x, int y, int w, int h) {
  if (w <= 0 || h <= 0) return;
  int x1 = min(SCREEN_W, x + w);
  int y1 = min(SCREEN_H, y + h);
  x = max(0, x);
  y = max(0, y);
  w = x1 - x;
  h = y1 - y;
  if (w <= 0 || h <= 0) return;
  if (dirtyCount >= MAX_DIRTY_RECTS) {
    dirtyOverflow = true;
    return;
  }
  dirtyRects[dirtyCount++] = {(int16_t)x, (int16_t)y,
                              (int16_t)w, (int16_t)h};
}

void addBannerDirtyRects() {
  for (int x = 0; x < SCREEN_W; x += 80) {
    addDirtyRect(x, 0, min(80, SCREEN_W - x), 18);
  }
}

void flushRect(int rx, int ry, int rw, int rh) {
  uint16_t *buf = rectCanvas.getBuffer();
  int stride = rectCanvas.width();
  // 把 rectCanvas 中带 stride 的多行数据压紧成连续的一整块。
  // Adafruit 的 writePixels 每次调用都会开启/结束一次 SPI 传输，
  // 逐行写入会产生成百上千次事务，帧率被拖慢后就会看到闪烁。
  // 压紧后每个脏矩形只发一次连续传输，SPI 事务数量下降一个数量级。
  if (rw < stride) {
    for (int row = 1; row < rh; row++) {
      memmove(buf + row * rw, buf + row * stride, rw * sizeof(uint16_t));
    }
  }
  tft.setAddrWindow(rx, ry, rw, rh);
  tft.writePixels(buf, rw * rh);
}

void renderSceneRect(int rx, int ry, int rw, int rh);

static inline int dirtyRectArea(const DirtyRect &r) {
  return (int)r.w * (int)r.h;
}

// 合并彼此靠近的脏矩形，减少 SPI 事务数量；合并后的包围盒不能超过离屏画布尺寸。
void mergeDirtyRects() {
  bool changed = true;
  while (changed) {
    changed = false;
    for (int i = 0; i < dirtyCount && !changed; i++) {
      for (int j = i + 1; j < dirtyCount; j++) {
        DirtyRect &a = dirtyRects[i];
        DirtyRect &b = dirtyRects[j];
        int x1 = min(a.x, b.x);
        int y1 = min(a.y, b.y);
        int x2 = max(a.x + a.w, b.x + b.w);
        int y2 = max(a.y + a.h, b.y + b.h);
        int w = x2 - x1;
        int h = y2 - y1;
        if (w > RECT_CANVAS_W || h > RECT_CANVAS_H) continue;
        const int gap = 6;
        bool close = (a.x <= b.x + b.w + gap && b.x <= a.x + a.w + gap &&
                      a.y <= b.y + b.h + gap && b.y <= a.y + a.h + gap);
        if (!close) continue;
        // 避免把稀疏内容合并成过大的黑块，浪费带宽。
        if (w * h > dirtyRectArea(a) + dirtyRectArea(b) + 1800) continue;
        a.x = (int16_t)x1;
        a.y = (int16_t)y1;
        a.w = (int16_t)w;
        a.h = (int16_t)h;
        dirtyRects[j] = dirtyRects[dirtyCount - 1];
        dirtyCount--;
        changed = true;
        break;
      }
    }
  }
}

void flushDirtyRects() {
  if (dirtyCount == 0 && !dirtyOverflow) return;
  tft.startWrite();
  if (dirtyOverflow) {
    // 极端情况下退化为分块全屏刷新，仍然不会出现擦除黑帧
    for (int y = 0; y < SCREEN_H; y += RECT_CANVAS_H) {
      for (int x = 0; x < SCREEN_W; x += RECT_CANVAS_W) {
        int w = min(RECT_CANVAS_W, SCREEN_W - x);
        int h = min(RECT_CANVAS_H, SCREEN_H - y);
        renderSceneRect(x, y, w, h);
        flushRect(x, y, w, h);
      }
    }
  } else {
    mergeDirtyRects();
    for (int i = 0; i < dirtyCount; i++) {
      DirtyRect &r = dirtyRects[i];
      // 单个脏矩形可能大于离屏画布，按画布尺寸切片刷新。
      for (int ty = r.y; ty < r.y + r.h; ty += RECT_CANVAS_H) {
        for (int tx = r.x; tx < r.x + r.w; tx += RECT_CANVAS_W) {
          int w = min(RECT_CANVAS_W, r.x + r.w - tx);
          int h = min(RECT_CANVAS_H, r.y + r.h - ty);
          renderSceneRect(tx, ty, w, h);
          flushRect(tx, ty, w, h);
        }
      }
    }
  }
  tft.endWrite();
  dirtyCount = 0;
  dirtyOverflow = false;
}

void drawText(const String &text, int x, int y, uint16_t color, uint8_t size = 2) {
  tft.setTextSize(size);
  tft.setTextColor(color);
  tft.setCursor(x, y);
  tft.print(text);
}

void drawCenterText(const String &text, int y, uint16_t color, uint8_t size = 2) {
  int textWidth = text.length() * 6 * size;
  int x = (SCREEN_W - textWidth) / 2;
  drawText(text, max(0, x), y, color, size);
}

void drawUtf8Text(const String &text, int x, int y, uint16_t color,
                  const uint8_t *font) {
  u8g2Tft.setFont(font);
  u8g2Tft.setFontMode(1);
  u8g2Tft.setForegroundColor(color);
  u8g2Tft.setBackgroundColor(ILI9341_BLACK);
  u8g2Tft.setCursor(x, y + u8g2Tft.getFontAscent());
  u8g2Tft.print(text);
}

void drawCenterUtf8(const String &text, int y, uint16_t color,
                    const uint8_t *font = u8g2_font_wqy16_t_gb2312) {
  u8g2Tft.setFont(font);
  int textWidth = u8g2Tft.getUTF8Width(text.c_str());
  drawUtf8Text(text, max(0, (SCREEN_W - textWidth) / 2), y, color, font);
}

String truncateUtf8ToWidth(const String &text, int maxWidth,
                           const uint8_t *font = u8g2_font_wqy12_t_gb2312) {
  u8g2Tft.setFont(font);
  if (u8g2Tft.getUTF8Width(text.c_str()) <= maxWidth) return text;

  String out = text;
  while (out.length() > 0) {
    int cut = out.length() - 1;
    while (cut > 0 && (out[cut] & 0xC0) == 0x80) cut--;
    out.remove(cut);
    if (u8g2Tft.getUTF8Width(out.c_str()) <= maxWidth) break;
  }
  return out;
}

// 通用透明贴图：只把非键色像素段写入屏幕，键色区域完全不覆盖底层画面
void blitCanvasTransparent(GFXcanvas16 &cv, int srcW, int srcH, int dstX, int dstY) {
  int x0 = max(0, -dstX);
  int y0 = max(0, -dstY);
  int x1 = min(srcW, SCREEN_W - dstX);
  int y1 = min(srcH, SCREEN_H - dstY);
  if (x1 <= x0 || y1 <= y0) return;

  uint16_t *buf = cv.getBuffer();
  int stride = cv.width();
  tft.startWrite();
  for (int row = y0; row < y1; row++) {
    uint16_t *line = buf + row * stride;
    int col = x0;
    while (col < x1) {
      if (line[col] == FISH_KEY_COLOR) { col++; continue; }
      int start = col;
      while (col < x1 && line[col] != FISH_KEY_COLOR) col++;
      tft.setAddrWindow(dstX + start, dstY + row, col - start, 1);
      tft.writePixels(line + start, col - start);
    }
  }
  tft.endWrite();
}

// 2:1 最近邻缩小：每个目标像素取源 2x2 块中最亮的非键色像素，细笔画不丢失
void downscaleHalf(GFXcanvas16 &src, GFXcanvas16 &dst, int srcW, int srcH) {
  dst.fillScreen(FISH_KEY_COLOR);
  uint16_t *sb = src.getBuffer();
  int sstride = src.width();
  int dw = min((int)dst.width(), (srcW + 1) / 2);
  int dh = min((int)dst.height(), (srcH + 1) / 2);
  for (int y = 0; y < dh; y++) {
    for (int x = 0; x < dw; x++) {
      uint16_t best = FISH_KEY_COLOR;
      uint16_t bestLum = 0;
      for (int dy = 0; dy < 2; dy++) {
        for (int dx = 0; dx < 2; dx++) {
          int sx = x * 2 + dx;
          int sy = y * 2 + dy;
          if (sx >= srcW || sy >= srcH) continue;
          uint16_t c = sb[sy * sstride + sx];
          if (c == FISH_KEY_COLOR) continue;
          uint16_t lum = (uint16_t)(((c >> 11) & 0x1F) * 2 +
                                    ((c >> 5) & 0x3F) + (c & 0x1F) * 2);
          if (lum >= bestLum) { bestLum = lum; best = c; }
        }
      }
      if (best != FISH_KEY_COLOR) dst.drawPixel(x, y, best);
    }
  }
}

// 通用透明缩放：每个目标像素取对应源矩形内最亮的非键色像素，细笔画不丢失
void scaleCanvas(GFXcanvas16 &src, GFXcanvas16 &dst, int srcW, int srcH,
                 int num, int den) {
  dst.fillScreen(FISH_KEY_COLOR);
  uint16_t *sb = src.getBuffer();
  int sstride = src.width();
  int dw = min((int)dst.width(), (srcW * num + den - 1) / den);
  int dh = min((int)dst.height(), (srcH * num + den - 1) / den);
  for (int y = 0; y < dh; y++) {
    int sy0 = (y * den) / num;
    int sy1 = ((y + 1) * den + num - 1) / num;
    if (sy1 <= sy0) sy1 = sy0 + 1;
    if (sy1 > srcH) sy1 = srcH;
    for (int x = 0; x < dw; x++) {
      int sx0 = (x * den) / num;
      int sx1 = ((x + 1) * den + num - 1) / num;
      if (sx1 <= sx0) sx1 = sx0 + 1;
      if (sx1 > srcW) sx1 = srcW;
      uint16_t best = FISH_KEY_COLOR;
      uint16_t bestLum = 0;
      for (int sy = sy0; sy < sy1; sy++) {
        for (int sx = sx0; sx < sx1; sx++) {
          uint16_t c = sb[sy * sstride + sx];
          if (c == FISH_KEY_COLOR) continue;
          uint16_t lum = (uint16_t)(((c >> 11) & 0x1F) * 2 +
                                    ((c >> 5) & 0x3F) + (c & 0x1F) * 2);
          if (lum >= bestLum) { bestLum = lum; best = c; }
        }
      }
      if (best != FISH_KEY_COLOR) dst.drawPixel(x, y, best);
    }
  }
}

// 画布到画布的透明合成：只拷贝非键色像素，用于把缩小后的鱼精灵放进局部画布
void blitCanvasToCanvas(GFXcanvas16 &src, int srcW, int srcH, GFXcanvas16 &dst,
                        int dstX, int dstY, int clipW, int clipH) {
  uint16_t *sb = src.getBuffer();
  int sstride = src.width();
  uint16_t *db = dst.getBuffer();
  int dstride = dst.width();
  for (int y = 0; y < srcH; y++) {
    int dy = dstY + y;
    if (dy < 0 || dy >= clipH) continue;
    for (int x = 0; x < srcW; x++) {
      int dx = dstX + x;
      if (dx < 0 || dx >= clipW) continue;
      uint16_t c = sb[y * sstride + x];
      if (c != FISH_KEY_COLOR) db[dy * dstride + dx] = c;
    }
  }
}

void renderGlyphTo(GFXcanvas16 &cv, const GFXfont &font, int cellW, char c,
                   uint16_t color, int baseline = FISH_BASELINE);

// 把水草字符画进脏矩形画布（rx/ry 为脏矩形在屏幕上的原点）
void drawBoldCharInRect(GFXcanvas16 &dst, int rx, int ry, char c,
                        int cellX, int topY, uint16_t color) {
  renderGlyphTo(boldGlyphCanvas, FreeMonoBold12pt7b, 12, c, color);
  blitCanvasToCanvas(boldGlyphCanvas, 24, 24, dst, cellX - rx, topY - ry,
                     dst.width(), dst.height());
}

// 把鱼食字符画进脏矩形画布
void drawRegularCharInRect(GFXcanvas16 &dst, int rx, int ry, char c,
                           int cellX, int topY, uint16_t color) {
  renderGlyphTo(foodGlyphCanvas, FreeMono9pt7b, FOOD_GLYPH_CELL, c, color,
                FOOD_BASELINE);
  downscaleHalf(foodGlyphCanvas, foodSmallCanvas, FOOD_SRC_W, FOOD_SRC_H);
  blitCanvasToCanvas(foodSmallCanvas, FOOD_GLYPH_W, FOOD_GLYPH_H, dst,
                     cellX - rx, topY - ry, dst.width(), dst.height());
}

// 单个字符透明绘制：与小鱼相同的键色贴图，不写黑色字符底块
void drawCharTransparent(char c, int x, int y, uint16_t color, uint8_t size) {
  int gw = 6 * size;
  int gh = 8 * size;
  glyphCanvas.fillScreen(FISH_KEY_COLOR);
  glyphCanvas.drawChar(0, 0, c, color, FISH_KEY_COLOR, size);
  blitCanvasTransparent(glyphCanvas, gw, gh, x, y);
}

// RGB565 颜色按位移变暗，用于字符光晕
uint16_t dimColor(uint16_t c, uint8_t shift) {
  uint16_t r = (c >> 11) & 0x1F;
  uint16_t g = (c >> 5) & 0x3F;
  uint16_t b = c & 0x1F;
  return ((r >> shift) << 11) | ((g >> shift) << 5) | (b >> shift);
}

// 把字符渲染进指定小画布（含 1px 暗色光晕），cellW 为等宽单元格宽度
void renderGlyphTo(GFXcanvas16 &cv, const GFXfont &font, int cellW, char c,
                   uint16_t color, int baseline) {
  GFXglyph *glyph = &font.glyph[c - font.first];
  int gw = pgm_read_byte(&glyph->width);
  int gx = (cellW - gw) / 2 - (int8_t)pgm_read_byte(&glyph->xOffset);
  uint16_t halo = dimColor(color, 1);

  cv.fillScreen(FISH_KEY_COLOR);
  cv.drawChar(gx - 1, baseline, c, halo, FISH_KEY_COLOR, 1);
  cv.drawChar(gx + 1, baseline, c, halo, FISH_KEY_COLOR, 1);
  cv.drawChar(gx, baseline - 1, c, halo, FISH_KEY_COLOR, 1);
  cv.drawChar(gx, baseline + 1, c, halo, FISH_KEY_COLOR, 1);
  cv.drawChar(gx, baseline, c, color, FISH_KEY_COLOR, 1);
}

// 粗体单字符透明绘制（水草/鱼食用）：cellX 为 12px 单元格左边缘，topY 为顶部
void drawBoldCharTransparent(char c, int cellX, int topY, uint16_t color) {
  renderGlyphTo(boldGlyphCanvas, FreeMonoBold12pt7b, 12, c, color);
  blitCanvasTransparent(boldGlyphCanvas, 24, 24, cellX, topY);
}

// 9pt 小鱼食透明绘制：先按 9pt 渲染，再缩小 50%，避免鱼食看起来像大鱼块
void drawRegularCharTransparent(char c, int cellX, int topY, uint16_t color) {
  renderGlyphTo(foodGlyphCanvas, FreeMono9pt7b, FOOD_GLYPH_CELL, c, color,
                FOOD_BASELINE);
  downscaleHalf(foodGlyphCanvas, foodSmallCanvas, FOOD_SRC_W, FOOD_SRC_H);
  blitCanvasTransparent(foodSmallCanvas, FOOD_GLYPH_W, FOOD_GLYPH_H, cellX, topY);
}

// 把字形最近邻缩放到目标画布（泡泡用，仅初始化时执行）
void buildScaledGlyph(GFXcanvas16 &srcCv, GFXcanvas16 &dst, const GFXfont &font,
                      int cellW, char c, uint16_t color) {
  renderGlyphTo(srcCv, font, cellW, c, color);
  GFXglyph *glyph = &font.glyph[c - font.first];
  int gw = pgm_read_byte(&glyph->width);
  int gh = pgm_read_byte(&glyph->height);
  int gx = (cellW - gw) / 2 - (int8_t)pgm_read_byte(&glyph->xOffset);
  int gy = FISH_BASELINE + (int8_t)pgm_read_byte(&glyph->yOffset);
  // drawChar 实际像素起点还要再加一次 xOffset，包围盒按真实像素范围取
  int px = gx + (int8_t)pgm_read_byte(&glyph->xOffset);
  int sx = px - 1, sy = gy - 1, sw = gw + 2, sh = gh + 2;
  uint16_t *src = srcCv.getBuffer();
  int stride = srcCv.width();
  int srcW = srcCv.width(), srcH = srcCv.height();
  int dw = dst.width(), dh = dst.height();
  dst.fillScreen(FISH_KEY_COLOR);
  for (int y = 0; y < dh; y++) {
    int syy = sy + y * sh / dh;
    for (int x = 0; x < dw; x++) {
      int sxx = sx + x * sw / dw;
      uint16_t c16 = FISH_KEY_COLOR;
      if (sxx >= 0 && sxx < srcW && syy >= 0 && syy < srcH) {
        c16 = src[syy * stride + sxx];
      }
      dst.drawPixel(x, y, c16);
    }
  }
}

GFXcanvas16* bubbleGlyphFor(uint8_t r) {
  if (r <= 2) return &bubbleGlyphSmall;
  if (r <= 4) return &bubbleGlyphMed;
  return &bubbleGlyphLarge;
}

static inline bool rectsOverlap(int ax, int ay, int aw, int ah,
                                int bx, int by, int bw, int bh) {
  return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

// 把屏幕上的一个矩形区域完整合成到离屏画布：水草 -> 泡泡 -> 鱼食 -> 小鱼 -> 状态栏。
// 画布先铺黑底，所有元素都画好后再一次性写屏，因此不会出现“先擦黑再重绘”的闪烁。
void renderSceneRect(int rx, int ry, int rw, int rh) {
  rectCanvas.fillScreen(ILI9341_BLACK);

  // 1. 底部水草（荧光绿粗体括号）
  int cols[] = {60, 180};
  const uint16_t seaweedGreen = 0x3FE2;
  for (int idx = 0; idx < 2; idx++) {
    for (int row = 0; row < 3; row++) {
      int cellX = cols[idx] + prevSway[idx][row];
      int topY = SCREEN_H - 22 - (row * 18);
      if (!rectsOverlap(rx, ry, rw, rh, cellX - 1, topY - 1, 26, 26)) continue;
      drawBoldCharInRect(rectCanvas, rx, ry, (row % 2 == 0) ? '(' : ')',
                         cellX, topY, seaweedGreen);
    }
  }

  // 2. 泡泡
  for (int i = 0; i < MAX_BUBBLES; i++) {
    if (!bubbles[i].active) continue;
    GFXcanvas16 *bc = bubbleGlyphFor(bubbles[i].radius);
    int bw = bc->width(), bh = bc->height();
    int bx = bubbles[i].prevX - bw / 2;
    int by = bubbles[i].prevY - bh / 2;
    if (!rectsOverlap(rx, ry, rw, rh, bx, by, bw, bh)) continue;
    blitCanvasToCanvas(*bc, bw, bh, rectCanvas, bx - rx, by - ry, rw, rh);
  }

  // 3. 鱼食
  for (int i = 0; i < MAX_FOOD; i++) {
    if (!foods[i].active) continue;
    int fx = foods[i].prevX;
    int fy = foods[i].prevY;
    if (!rectsOverlap(rx, ry, rw, rh, fx - 1, fy - 1,
                      FOOD_GLYPH_W + 2, FOOD_GLYPH_H + 2)) continue;
    drawRegularCharInRect(rectCanvas, rx, ry, foods[i].symbol,
                          fx, fy, foods[i].color);
  }

  // 4. 两条小鱼（使用当前帧已缩放好的精灵画布）
  for (int i = 0; i < 2; i++) {
    if (!fishSpriteValid[i]) continue;
    int fx = fishNx[i];
    int fy = fishNy[i] - FISH_WIGGLE_OFF;
    int fw = fishScaledW[i];
    int fh = fishScaledH[i];
    if (!rectsOverlap(rx, ry, rw, rh, fx, fy, fw, fh)) continue;
    blitCanvasToCanvas(*fishCanvases[i], fw, fh, rectCanvas,
                       fx - rx, fy - ry, rw, rh);
  }

  // 5. 顶部状态横幅（最上层）
  if (!bannerCleared && statusBanner.length() > 0 &&
      rectsOverlap(rx, ry, rw, rh, 0, 0, SCREEN_W, 18)) {
    blitCanvasToCanvas(bannerCanvas, SCREEN_W, 18, rectCanvas,
                       -rx, -ry, rw, rh);
  }
}

// ASCII 字符小鱼：><(((o> / <o)))><，支持 12pt 蓝鱼与 9pt 橙鱼 + 1px 光晕
void drawFishSprite(GFXcanvas16 &g, int x, int y, int dir, bool mouthOpen,
                    uint16_t color, const GFXfont* font, int cellW, int baseline,
                    unsigned long now) {
  const char* sprite = (dir == 1) ? (mouthOpen ? "><(((o<" : "><(((o>")
                                   : (mouthOpen ? ">o)))><" : "<o)))><");
  int len = strlen(sprite);
  float wiggleRate = 150.0f;
  uint16_t halo = dimColor(color, 1);
  int waveY[8];
  float scale = cellW / (float)FISH_CHAR_W;

  g.setFont(font);

  for (int k = 0; k < len; k++) {
    int distFromHead = (dir == 1) ? (len - 1 - k) : k;
    float phase = (now / wiggleRate) - (distFromHead * 0.85f);
    float amp = (1.3f + (distFromHead * 0.52f)) * scale;
    waveY[k] = (int)round(sin(phase) * amp);
  }

  // 先铺一层暗色 1px 光晕，再画主色，模拟图片里的发光感
  for (int k = 0; k < len; k++) {
    int cx = x + k * cellW;
    int by = y + baseline + waveY[k];
    g.drawChar(cx - 1, by, sprite[k], halo, FISH_KEY_COLOR, 1);
    g.drawChar(cx + 1, by, sprite[k], halo, FISH_KEY_COLOR, 1);
    g.drawChar(cx, by - 1, sprite[k], halo, FISH_KEY_COLOR, 1);
    g.drawChar(cx, by + 1, sprite[k], halo, FISH_KEY_COLOR, 1);
  }
  for (int k = 0; k < len; k++) {
    g.drawChar(x + k * cellW, y + baseline + waveY[k],
               sprite[k], color, FISH_KEY_COLOR, 1);
  }
}

// 每条鱼独立的差分渲染状态：记录上一帧实际点亮的像素，避免整块擦黑造成闪烁
struct FishRenderState {
  uint8_t mask[(FISH_CANVAS_W * FISH_CANVAS_H + 7) / 8];
  int drawX, drawY, drawW, drawH;
  bool valid;
  bool drawnThisFrame;
};
FishRenderState fishRender[2];

static inline bool fishMaskGet(FishRenderState &rs, int x, int y) {
  int idx = y * FISH_CANVAS_W + x;
  return (rs.mask[idx >> 3] >> (idx & 7)) & 0x01;
}

static inline void fishMaskSet(FishRenderState &rs, int x, int y) {
  int idx = y * FISH_CANVAS_W + x;
  rs.mask[idx >> 3] |= (uint8_t)(1 << (idx & 7));
}

// 只擦除指定鱼上一帧实际字符像素，不再擦整块黑框
void eraseFishFrame(int idx) {
  FishRenderState &rs = fishRender[idx];
  if (!rs.valid) return;
  tft.startWrite();
  for (int row = 0; row < rs.drawH; row++) {
    int sy = rs.drawY + row;
    int col = 0;
    while (col < rs.drawW) {
      if (!fishMaskGet(rs, col, row)) { col++; continue; }
      int start = col;
      while (col < rs.drawW && fishMaskGet(rs, col, row)) col++;
      tft.writeFillRect(rs.drawX + start, sy, col - start, 1, ILI9341_BLACK);
    }
  }
  tft.endWrite();
  rs.valid = false;
}

// 叠加贴图：旧帧已在同一帧开头统一擦除，这里只写新字符像素。
// 两条鱼重叠时后画的鱼覆盖先画的鱼，未重叠部分保持透明，不会互相擦出黑块。
void blitFishDiff(int idx, GFXcanvas16 &cv, int dstX, int dstY, int w, int h) {
  if (w <= 0 || h <= 0) return;
  FishRenderState &rs = fishRender[idx];
  uint16_t *buf = cv.getBuffer();
  int stride = cv.width();

  tft.startWrite();
  for (int row = 0; row < h; row++) {
    uint16_t *line = buf + row * stride;
    int col = 0;
    while (col < w) {
      if (line[col] == FISH_KEY_COLOR) { col++; continue; }
      int start = col;
      while (col < w && line[col] != FISH_KEY_COLOR) col++;
      tft.setAddrWindow(dstX + start, dstY + row, col - start, 1);
      tft.writePixels(line + start, col - start);
    }
  }
  tft.endWrite();

  memset(rs.mask, 0, sizeof(rs.mask));
  for (int row = 0; row < h; row++) {
    uint16_t *line = buf + row * stride;
    for (int col = 0; col < w; col++) {
      if (line[col] != FISH_KEY_COLOR) fishMaskSet(rs, col, row);
    }
  }
  rs.drawX = dstX;
  rs.drawY = dstY;
  rs.drawW = w;
  rs.drawH = h;
  rs.valid = true;
}

// 重置一条鱼的巡游状态（放入屏幕后从指定位置开始）
void resetFishState(Fish &f, float x, float y, int dir) {
  f.x = x;
  f.y = y;
  f.vx = dir * NORMAL_MAX_VX * FISH_SPEED_SCALE;
  f.vy = 0.0f;
  f.targetY = y;
  f.prevX = (int)x;
  f.prevY = (int)y;
  f.dir = dir;
  f.nextBubbleTime = millis() + random(700, 1800);
  f.bubblesLeftInBurst = 0;
  f.nextWanderTime = millis() + random(1800, 3200);
  f.chewUntil = 0;
  f.turnCooldown = 0;
  f.searchPhase = 0.0f;
  f.wasChasing = false;
  f.loc = LOC_TFT;
}

// 召回：向距离更近的一侧屏幕边缘游出，完全离开后切到网页端
void recallFishToWeb(Fish &f) {
  if (f.loc == LOC_TFT || f.loc == LOC_ENTERING_TFT) {
    f.loc = LOC_EXITING_TFT;
    f.dir = ((f.x + f.spriteW / 2.0f) > (SCREEN_W / 2.0f)) ? 1 : -1;
  }
}

// 放入：从左侧屏幕边缘缓缓游入，先清掉该鱼上一帧的残留像素
void releaseFishToTft(Fish &f, int idx) {
  if (f.loc == LOC_WEB || f.loc == LOC_EXITING_TFT) {
    // 不直接擦屏，只登记旧鱼位置的脏矩形，由主循环统一离屏合成后刷新
    if (fishSpriteValid[idx]) {
      addDirtyRect(fishNx[idx] - 1, fishNy[idx] - FISH_WIGGLE_OFF - 1,
                   fishScaledW[idx] + 2, fishScaledH[idx] + 2);
      fishSpriteValid[idx] = false;
    }
    f.x = -f.spriteW - 4.0f;
    f.y = 110.0f;
    f.prevX = (int)f.x;
    f.prevY = (int)f.y;
    f.vx = ENTER_SLOW_VX;
    f.vy = 0.0f;
    f.dir = 1;
    f.loc = LOC_ENTERING_TFT;
  }
}

// 擦除阶段结束后补绘顶部横幅（透明文字，不写黑底）
void redrawBannerIfActive() {
  if (!bannerCleared && statusBanner.length() > 0) {
    drawUtf8Text(statusBanner, 6, 1, ILI9341_CYAN, u8g2_font_wqy12_t_gb2312);
  }
}

void showMessage(const String &line1, const String &line2 = "", uint16_t color = ILI9341_WHITE) {
  tft.fillScreen(ILI9341_BLACK);
  drawCenterUtf8(line1, 82, color, u8g2_font_wqy16_t_gb2312);
  if (line2.length() > 0) {
    drawCenterUtf8(line2, 116, ILI9341_YELLOW, u8g2_font_wqy16_t_gb2312);
  }
}

void loadSavedWifi() {
  wifiPrefs.begin("fishwifi", true);
  savedSSID = wifiPrefs.getString("ssid", "");
  savedPassword = wifiPrefs.getString("pass", "");
  wifiPrefs.end();
  savedSSID.trim();
  hasSavedWifi = savedSSID.length() > 0;
}

void saveWifiCredentials(const String& ssid, const String& pass) {
  wifiPrefs.begin("fishwifi", false);
  wifiPrefs.putString("ssid", ssid);
  wifiPrefs.putString("pass", pass);
  wifiPrefs.end();
  savedSSID = ssid;
  savedPassword = pass;
  hasSavedWifi = true;
}

void clearSavedWifi() {
  wifiPrefs.begin("fishwifi", false);
  wifiPrefs.clear();
  wifiPrefs.end();
  savedSSID = "";
  savedPassword = "";
  hasSavedWifi = false;
}

void drawProvisioningScreen() {
  tft.fillScreen(ILI9341_BLACK);
  drawCenterUtf8("Wi-Fi 配网", 18, ILI9341_YELLOW, u8g2_font_wqy16_t_gb2312);
  drawCenterUtf8("连接热点 FishTank-C6", 58, ILI9341_CYAN,
                 u8g2_font_wqy12_t_gb2312);
  drawCenterUtf8("密码 12345678", 82, ILI9341_WHITE,
                 u8g2_font_wqy12_t_gb2312);
  drawCenterUtf8("浏览器打开", 118, ILI9341_WHITE,
                 u8g2_font_wqy12_t_gb2312);
  drawCenterUtf8("http://192.168.4.1", 142, ILI9341_GREEN,
                 u8g2_font_wqy12_t_gb2312);
  drawCenterUtf8("选择 Wi-Fi 并连接", 184, ILI9341_CYAN,
                 u8g2_font_wqy12_t_gb2312);
}

bool connectStaBlocking(const String& ssid, const String& pass,
                        unsigned long timeoutMs = 15000) {
  if (apRadioActive) {
    if (WiFi.getMode() != WIFI_AP_STA) WiFi.mode(WIFI_AP_STA);
  } else {
    WiFi.mode(WIFI_STA);
  }
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false, false);
  delay(200);
  WiFi.begin(ssid.c_str(), pass.c_str());

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < timeoutMs) {
    delay(250);
  }
  return WiFi.status() == WL_CONNECTED;
}

void onWifiConnected(const String& ssid, const String& pass) {
  wifiSetupState = WIFI_SETUP_READY;
  provisioningMode = false;
  wifiLostAt = 0;
  saveWifiCredentials(ssid, pass);
  WiFi.setAutoReconnect(true);
  Serial.printf("WiFi connected: %s  IP: %s\n", WiFi.SSID().c_str(),
                WiFi.localIP().toString().c_str());
  startFishTank();
  setupWebServer();

  if (apRadioActive) {
    apShutdownPending = true;
    apShutdownAt = millis() + 15000;
    showBanner("已连接 " + ssid + "，热点15秒后关闭", 12000);
  } else {
    showBanner("网页地址: http://" + WiFi.localIP().toString(), 15000);
  }
}

void startProvisioningAp() {
  provisioningMode = true;
  wifiSetupState = WIFI_SETUP_AP;
  apShutdownPending = false;
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(PROVISION_AP_SSID, PROVISION_AP_PASS);
  apRadioActive = true;
  setupWebServer();
  drawProvisioningScreen();
  Serial.printf("Provisioning AP: %s  http://%s\n", PROVISION_AP_SSID,
                WiFi.softAPIP().toString().c_str());
}

void connectSavedWifi() {
  if (!hasSavedWifi) {
    savedSSID = DEFAULT_WIFI_SSID;
    savedPassword = DEFAULT_WIFI_PASS;
    hasSavedWifi = true;
  }

  wifiSetupState = WIFI_SETUP_CONNECTING;
  provisioningMode = false;
  showMessage("正在连接 Wi-Fi", savedSSID, ILI9341_WHITE);

  if (connectStaBlocking(savedSSID, savedPassword)) {
    onWifiConnected(savedSSID, savedPassword);
    return;
  }

  // 缓存网络失败时回退到默认 223101，避免旧记录导致无法直连。
  if (savedSSID != DEFAULT_WIFI_SSID) {
    showMessage("尝试默认 Wi-Fi", DEFAULT_WIFI_SSID, ILI9341_YELLOW);
    if (connectStaBlocking(DEFAULT_WIFI_SSID, DEFAULT_WIFI_PASS)) {
      onWifiConnected(DEFAULT_WIFI_SSID, DEFAULT_WIFI_PASS);
      return;
    }
  }

  WiFi.disconnect(false, false);
  showMessage("Wi-Fi 连接失败", "进入热点配网...", ILI9341_YELLOW);
  delay(1200);
  startProvisioningAp();
}

void handleWifiLoop(unsigned long now) {
  if (provisioningMode) return;

  if (WiFi.status() == WL_CONNECTED) {
    wifiLostAt = 0;
    return;
  }

  if (wifiLostAt == 0) {
    wifiLostAt = now;
    showBanner("Wi-Fi 已断开，正在重连...", 8000);
    WiFi.reconnect();
  } else if (now - wifiLostAt > 15000) {
    wifiLostAt = 0;
    startProvisioningAp();
  }
}

void handleApShutdown(unsigned long now) {
  if (!apShutdownPending || now < apShutdownAt) return;
  WiFi.softAPdisconnect(true);
  apRadioActive = false;
  apShutdownPending = false;
  Serial.println("Provisioning AP stopped.");
  showBanner("网页地址: http://" + WiFi.localIP().toString(), 12000);
}

// ================= 7. 投喂与气泡逻辑 =================
void emitOneBubble(Fish &f) {
  for (int i = 0; i < MAX_BUBBLES; i++) {
    if (!bubbles[i].active) {
      float startX = (f.dir == 1) ? (f.x + f.spriteW + 3) : (f.x - 5);
      float startY = f.y + f.spriteH * 0.55f + random(-2, 3);

      if (startX < 8 || startX > SCREEN_W - 8 || startY < 8) return;

      int sizeRoll = random(0, 100);
      uint8_t r;
      float speedFactor;
      if (sizeRoll < 55) {
        r = random(1, 3);
        speedFactor = 0.85f + (random(0, 15) / 100.0f);
      } else if (sizeRoll < 87) {
        r = random(3, 5);
        speedFactor = 1.00f + (random(0, 15) / 100.0f);
      } else {
        r = random(5, 7);
        speedFactor = 1.18f + (random(0, 15) / 100.0f);
      }

      bubbles[i].x = startX;
      bubbles[i].y = startY;
      bubbles[i].prevX = (int)startX;
      bubbles[i].prevY = (int)startY;
      bubbles[i].radius = r;
      bubbles[i].vy = BUBBLE_FLOAT_SPEED * speedFactor;
      bubbles[i].phase = random(0, 628) / 100.0f;
      bubbles[i].active = true;
      break;
    }
  }
}

void spawnFoodFromTop(int centerX) {
  const char foodChars[] = {'o', 'o', 'o', 'o', '*', '.'};
  // 全部使用黄色系，避免出现白色鱼食
  const uint16_t foodColors[] = {0xFFE0, 0xFFC0, 0xFFA0, 0xFF80};

  int count = random(7, 11);
  int spawned = 0;

  for (int i = 0; i < MAX_FOOD && spawned < count; i++) {
    if (!foods[i].active) {
      float fx = constrain(centerX + random(-45, 46), 16, SCREEN_W - 16);
      float fy = random(18, 32); // 避开顶部状态文字区域

      foods[i].x = fx;
      foods[i].y = fy;
      foods[i].prevX = (int)fx;
      foods[i].prevY = (int)fy;
      foods[i].vy = random(4, 8) / 10.0f;
      foods[i].symbol = foodChars[random(0, sizeof(foodChars))];
      foods[i].color = foodColors[random(0, 4)];
      // 鱼食统一用最小字号，和泡泡一样小巧
      foods[i].textSize = 1;
      foods[i].active = true;
      spawned++;
    }
  }
}

// ================= 8. 手机 Web 网页界面 (含 Wi-Fi 配置 + 同步鱼缸 + 控制按钮) =================
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="zh">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1.0,maximum-scale=1.0,user-scalable=no">
<meta http-equiv="Cache-Control" content="no-store, no-cache, must-revalidate, max-age=0">
<meta http-equiv="Pragma" content="no-cache">
<meta http-equiv="Expires" content="0">
<title>ESP32-C6 全息鱼缸</title>
<style>
  * { box-sizing: border-box; margin: 0; padding: 0; }
  body { background: #070b12; color: #e2e8f0; font-family: -apple-system, BlinkMacSystemFont, sans-serif; min-height: 100vh; }
  #appContent { width: 100%; display: flex; flex-direction: column; align-items: center; padding: 14px; }
  #appContent.show { display: flex; }
  h2 { color: #00e5ff; font-size: 19px; margin-bottom: 4px; letter-spacing: 1px; }
  .status-bar { font-size: 12px; color: #7dd3fc; margin-bottom: 12px; display: flex; align-items: center; gap: 8px; }
  .wifi-toggle { background: #1e293b; color: #94a3b8; border: 1px solid #334155; border-radius: 6px; padding: 3px 8px; font-size: 11px; cursor: pointer; }
  .tank-wrap { width: 100%; max-width: 360px; background: #000; border: 1.5px solid #1e293b; border-radius: 14px; overflow: hidden; box-shadow: 0 0 24px rgba(0, 229, 255, 0.12); position: relative; }
  canvas { display: block; width: 100%; height: auto; aspect-ratio: 1 / 1; background: #000; }
  .tank-hint { position: absolute; top: 8px; left: 10px; font-size: 11px; color: #64748b; pointer-events: none; }
  .controls { width: 100%; max-width: 360px; display: grid; grid-template-columns: repeat(2, 1fr); gap: 10px; margin-top: 14px; }
  button.act { border: none; border-radius: 10px; padding: 13px 6px; font-size: 15px; font-weight: bold; cursor: pointer; transition: transform 0.1s, opacity 0.2s; }
  button.act:active { transform: scale(0.95); }
  .btn-feed { background: #f59e0b; color: #000; grid-column: span 2; }
  .btn-recall { background: #0ea5e9; color: #000; }
  .btn-release { background: #10b981; color: #000; }
  .btn-fish2 { background: #f97316; color: #000; }
  .wifi-overlay { position: fixed; inset: 0; z-index: 100; background: rgba(3, 7, 18, 0.96); display: flex; align-items: center; justify-content: center; padding: 18px; }
  .wifi-overlay.hidden { display: none; }
  .wifi-card { width: 100%; max-width: 380px; background: #0f172a; border: 1px solid #1e293b; border-radius: 14px; padding: 16px; box-shadow: 0 18px 60px rgba(0, 0, 0, 0.55); }
  .wifi-head { display: flex; align-items: center; justify-content: space-between; gap: 10px; margin-bottom: 10px; }
  .wifi-card h3 { font-size: 14px; color: #38bdf8; margin-bottom: 10px; }
  .wifi-head h3 { margin-bottom: 0; }
  .wifi-close { display: none; background: #1e293b; color: #cbd5e1; border: 1px solid #334155; border-radius: 7px; padding: 5px 10px; font-size: 12px; cursor: pointer; }
  .wifi-help { font-size: 12px; color: #94a3b8; line-height: 1.7; background: #111c2e; border: 1px solid #1e293b; border-radius: 9px; padding: 10px 12px; margin-bottom: 12px; }
  .wifi-help b { color: #7dd3fc; }
  .row { display: flex; gap: 6px; margin-bottom: 8px; }
  input, select { width: 100%; background: #1e293b; border: 1px solid #334155; color: #fff; padding: 9px 10px; border-radius: 8px; font-size: 14px; outline: none; }
  .btn-scan { background: #334155; color: #e2e8f0; border: none; border-radius: 8px; padding: 0 12px; font-size: 13px; white-space: nowrap; cursor: pointer; }
  .btn-scan:disabled { opacity: 0.55; }
  .wifi-cur { display: flex; align-items: center; justify-content: space-between; gap: 8px; background: #0b2b22; border: 1px solid #14532d; color: #86efac; border-radius: 9px; padding: 8px 10px; font-size: 12px; margin-bottom: 10px; }
  .wifi-cur b { color: #4ade80; }
  .btn-save { width: 100%; background: #00e5ff; color: #000; border: none; border-radius: 8px; padding: 10px; font-size: 14px; font-weight: bold; cursor: pointer; margin-top: 4px; }
  #wifiMsg { font-size: 12px; color: #fbbf24; margin-top: 8px; text-align: center; line-height: 1.5; }
</style>
</head>
<body>
  <div id="appContent">
  <h2>🐠 ESP32-C6 全息鱼缸</h2>
  <div class="status-bar">
    <span id="locText">状态同步中...</span>
    <span id="netText"></span>
    <button class="wifi-toggle" id="wifiToggleBtn" onclick="toggleWifi()" style="display:none">⚙️ Wi-Fi 设置</button>
  </div>

  <!-- 网页端同款鱼缸 -->
  <div class="tank-wrap">
    <div class="tank-hint" id="tankHint">网页鱼缸 · 同步待命</div>
    <canvas id="tank" width="240" height="240"></canvas>
  </div>

  <!-- 双鱼控制按钮：1=蓝色小鱼，2=橙色小鱼 -->
  <div class="controls">
    <button class="act btn-feed" onclick="doAction('/feed')">🍤 投喂</button>
    <button class="act btn-release" onclick="doAction('/release1')">🌊 放入1</button>
    <button class="act btn-release btn-fish2" onclick="doAction('/release2')">🌊 放入2</button>
    <button class="act btn-recall" onclick="doAction('/recall1')">🎣 召回1</button>
    <button class="act btn-recall btn-fish2" onclick="doAction('/recall2')">🎣 召回2</button>
  </div>
  </div>

  <!-- 未连接时自动弹出的 Wi-Fi 配网弹窗 -->
  <div class="wifi-overlay hidden" id="wifiOverlay">
  <div class="wifi-card" id="wifiPanel">
    <div class="wifi-head">
      <h3>📡 连接 Wi-Fi 后显示鱼缸</h3>
      <button class="wifi-close" id="wifiClose" onclick="closeWifi()">关闭</button>
    </div>
    <div class="wifi-help" id="wifiHelp">
      1. 手机连接热点 <b>FishTank-C6</b>，密码 <b>12345678</b><br>
      2. 浏览器打开 <b>http://192.168.4.1</b><br>
      3. 选择家里 Wi-Fi 并输入密码，连接成功后即可控制鱼缸
    </div>
    <div class="wifi-cur" id="wifiCur" style="display:none">
      <span>当前连接：<b id="curSsid">-</b></span>
      <button class="btn-scan" onclick="forgetWifi()">切换网络</button>
    </div>
    <div class="row">
      <select id="ssidSelect" onchange="pickSsid(this.value)">
        <option value="">-- 正在扫描附近 Wi-Fi --</option>
      </select>
      <button class="btn-scan" id="scanBtn" onclick="scanWifi()">扫描</button>
    </div>
    <div class="row">
      <input type="text" id="ssid" placeholder="输入 Wi-Fi 名称 (SSID)">
    </div>
    <div class="row">
      <input type="password" id="pass" placeholder="输入 Wi-Fi 密码">
    </div>
    <button class="btn-save" id="connectBtn" onclick="connectWifi()">连接</button>
    <div id="wifiMsg"></div>
  </div>
  </div>

<script>
const cvs = document.getElementById('tank');
const ctx = cvs.getContext('2d');

// 网页端双鱼状态: 'HIDDEN'(在硬件屏幕里), 'ENTERING'(从边缘游入网页), 'SWIMMING'(在网页游动), 'EXITING'(游出网页返回屏幕)
// 1 = 蓝色 12pt 小鱼, 2 = 橙色 9pt 小鱼
let serverLocs = [-1, -1]; // 0:LOC_TFT, 1:LOC_EXITING_TFT, 2:LOC_WEB, 3:LOC_ENTERING_TFT
let staConnected = false;
let lastStaConnected = null;
let wifiManuallyOpen = false;
let currentApIp = '';
let currentSsid = '';

const wFishes = [
  {
    id: 1, state: 'HIDDEN', x: -100, y: 110, dir: 1,
    artR: '><(((o>', artL: '<o)))><', openR: '><(((o<', openL: '>o)))><',
    color: '#00E5FF', fontSize: 12, cellW: 7,
    chewUntil: 0, nextBubble: 0
  },
  {
    id: 2, state: 'HIDDEN', x: -80, y: 150, dir: 1,
    artR: '><(((o>', artL: '<o)))><', openR: '><(((o<', openL: '>o)))><',
    color: '#FFA500', fontSize: 8, cellW: 5,
    chewUntil: 0, nextBubble: 0
  }
];
let wBubbles = [];
let wFoods = [];
let recallHoldUntil = [0, 0]; // 召回后短暂保持网页鱼可见，避免状态轮询把它重置回隐藏

function fishWidth(f) { return f.artR.length * f.cellW; }

// 手机端 ASCII 字符小鱼，逐字符摆动；两条鱼使用各自字号与颜色
function drawWebFish(f, now) {
  const mouthOpen = now < f.chewUntil && Math.floor(now / 100) % 2 === 1;
  const sp = f.dir === 1 ? (mouthOpen ? f.openR : f.artR)
                         : (mouthOpen ? f.openL : f.artL);
  ctx.save();
  ctx.font = `bold ${f.fontSize}px monospace`;
  ctx.textAlign = 'left';
  ctx.textBaseline = 'alphabetic';
  ctx.fillStyle = f.color;
  for (let k = 0; k < sp.length; k++) {
    const distHead = f.dir === 1 ? (sp.length - 1 - k) : k;
    const waveY = Math.sin(now / 150 - distHead * 0.85) * (1.3 + distHead * 0.5) * (f.cellW / 12);
    ctx.fillText(sp[k], f.x + k * f.cellW, f.y + waveY);
  }
  ctx.restore();
}

function setAppVisible(show) {
  document.getElementById('appContent').classList.toggle('show', show);
}

function setWifiOverlay(show, allowClose) {
  document.getElementById('wifiOverlay').classList.toggle('hidden', !show);
  document.getElementById('wifiClose').style.display = allowClose ? 'inline-block' : 'none';
}

function toggleWifi() {
  wifiManuallyOpen = true;
  setWifiOverlay(true, true);
  if (!staConnected && document.getElementById('ssidSelect').options.length <= 1) scanWifi();
}

function closeWifi() {
  wifiManuallyOpen = false;
  setWifiOverlay(false, true);
}

function pickSsid(v) {
  if (!v) return;
  document.getElementById('ssid').value = v;
  document.getElementById('pass').focus();
}

async function scanWifi() {
  const msg = document.getElementById('wifiMsg');
  const sel = document.getElementById('ssidSelect');
  const btn = document.getElementById('scanBtn');
  msg.textContent = '正在扫描周围 Wi-Fi，请稍候约 3 秒...';
  if (btn) { btn.disabled = true; btn.textContent = '扫描中'; }
  try {
    const res = await fetch('/scan');
    const list = await res.json();
    list.sort((a, b) => b.rssi - a.rssi);
    sel.innerHTML = '<option value="">-- 请选择要连接的 Wi-Fi --</option>';
    list.forEach(item => {
      const opt = document.createElement('option');
      opt.value = item.ssid;
      opt.textContent = `${item.enc === 0 ? '🔓' : '🔒'} ${item.ssid}  ${item.rssi}dBm`;
      sel.appendChild(opt);
    });
    if (list.length === 0) {
      msg.textContent = '没有扫描到 Wi-Fi，请手动输入 Wi-Fi 名称';
    } else {
      msg.textContent = `扫描完成，共 ${list.length} 个网络，请在上方下拉框选择`;
    }
  } catch (e) {
    msg.textContent = '扫描失败，请重试或手动输入 Wi-Fi 名称';
  } finally {
    if (btn) { btn.disabled = false; btn.textContent = '扫描'; }
  }
}

async function forgetWifi() {
  if (!confirm('断开当前 Wi-Fi 并重新进入热点配网？')) return;
  try { await fetch('/forget'); } catch (e) {}
  document.getElementById('wifiMsg').textContent = '已请求重新配网，请连接热点 FishTank-C6 后刷新页面。';
}

async function connectWifi() {
  const ssid = document.getElementById('ssid').value.trim();
  const pass = document.getElementById('pass').value;
  const msg = document.getElementById('wifiMsg');
  const btn = document.getElementById('connectBtn');
  if (!ssid) { msg.textContent = '请输入 Wi-Fi 名称'; return; }
  msg.textContent = '正在连接路由器，请保持设备通电，最多等待约 10 秒...';
  btn.disabled = true;
  btn.textContent = '正在连接...';
  try {
    const res = await fetch(`/connect?ssid=${encodeURIComponent(ssid)}&pass=${encodeURIComponent(pass)}`);
    const data = await res.json();
    if (data.ok) {
      staConnected = true;
      wifiManuallyOpen = false;
      currentSsid = data.ssid || ssid;
      if (data.apIp) currentApIp = data.apIp;
      msg.innerHTML = `✅ 已连接 <b>${data.ssid || ssid}</b><br>设备 IP: <b>http://${data.ip}</b>`;
      setWifiOverlay(false, true);
      setAppVisible(true);
      pollStatus();
    } else {
      staConnected = false;
      wifiManuallyOpen = true;
      setAppVisible(true);
      setWifiOverlay(true, true);
      msg.innerHTML = '❌ 连接失败，请检查密码后重试。';
    }
  } catch (e) {
    staConnected = false;
    wifiManuallyOpen = true;
    setAppVisible(true);
    setWifiOverlay(true, true);
    msg.innerHTML = '❌ 请求超时，设备可能正在重连。<br>请查看设备屏幕上的 IP 后重试。';
  } finally {
    btn.disabled = false;
    btn.textContent = '连接';
  }
}

async function doAction(url) {
  if (url === '/feed') {
    // 网页鱼缸同步在偏左侧水面撒鱼食 ('o', '*', '.')
    const chars = ['o', 'o', 'o', 'o', '*', '.'];
    const cols = ['#FFD700', '#FFCC00', '#FFB300', '#F2C200'];
    for (let i = 0; i < 8; i++) {
      const ch = chars[Math.floor(Math.random() * chars.length)];
      wFoods.push({
        x: 90 + (Math.random() - 0.5) * 60,
        y: 12 + Math.random() * 16,
        vy: 0.45 + Math.random() * 0.3,
        ch: ch,
        col: cols[Math.floor(Math.random() * cols.length)],
        sz: ch === '*' ? 4 : (Math.random() > 0.4 ? 5 : 4)
      });
    }
  }
  const releaseMatch = url.match(/^\/release([12])$/);
  if (releaseMatch) {
    const f = wFishes[Number(releaseMatch[1]) - 1];
    if (f.state === 'SWIMMING' || f.state === 'ENTERING') {
      // 先让对应小鱼从网页边缘游出，再通知硬件屏幕缓缓游入
      f.state = 'EXITING';
      setTimeout(() => { fetch(url); }, 750);
      return;
    }
  }
  const recallMatch = url.match(/^\/recall([12])$/);
  if (recallMatch) {
    const idx = Number(recallMatch[1]) - 1;
    const f = wFishes[idx];
    recallHoldUntil[idx] = Date.now() + 4000;
    if (f.state === 'HIDDEN' || f.state === 'EXITING') {
      // 点击召回立即在网页端出现，不再等硬件鱼慢慢游出屏幕
      f.state = 'ENTERING';
      f.x = -fishWidth(f) * 0.55;
      f.y = idx === 0 ? 110 : 150;
      f.dir = 1;
      f.chewUntil = 0;
    }
  }
  await fetch(url);
}

async function pollStatus() {
  try {
    const res = await fetch('/status');
    const st = await res.json();
    staConnected = !!st.staConnected;
    if (st.apIp) currentApIp = st.apIp;
    if (st.ssid) currentSsid = st.ssid;
    document.getElementById('netText').textContent = staConnected ? ('📶 ' + (st.ssid || '已连接')) : '';
    document.getElementById('wifiCur').style.display = staConnected ? 'flex' : 'none';
    if (staConnected) document.getElementById('curSsid').textContent = st.ssid || '已连接';

    document.getElementById('wifiToggleBtn').style.display = staConnected ? 'none' : 'inline-block';

    if (!staConnected) {
      document.getElementById('netText').textContent = '📶 未连接';
      document.getElementById('wifiCur').style.display = 'none';
      document.getElementById('wifiHelp').innerHTML =
        `设备尚未连接 Wi-Fi<br>` +
        `请连接热点 <b>FishTank-C6</b>（密码 <b>12345678</b>）<br>` +
        `打开 <b>http://192.168.4.1</b> 后选择家里 Wi-Fi`;
      // 连接失败/掉线时才自动展示配网面板，且只弹一次
      if (lastStaConnected !== false) setWifiOverlay(true, true);
    } else {
      setAppVisible(true);
      wifiManuallyOpen = false;
      setWifiOverlay(false, true);
      document.getElementById('wifiHelp').innerHTML =
        `设备已连接 <b>${st.ssid || 'Wi-Fi'}</b><br>` +
        `设备 IP: <b>http://${st.ip || currentApIp}</b>`;
    }
    lastStaConnected = staConnected;
    const locs = [Number(st.loc1), Number(st.loc2)];
    const locNames = ['在屏幕', '游出中', '在网页', '游入中'];
    document.getElementById('locText').textContent =
      `蓝鱼：${locNames[locs[0]] || '-'} ｜ 橙鱼：${locNames[locs[1]] || '-'}`;
    document.getElementById('tankHint').textContent =
      locs.some(l => l === 2) ? '网页鱼缸 · 游动中' : '网页鱼缸 · 同步待命';

    // 两条鱼各自同步跨屏状态
    const nowMs = Date.now();
    for (let i = 0; i < 2; i++) {
      const f = wFishes[i];
      const loc = locs[i];
      if (loc === 2 && (f.state === 'HIDDEN' || f.state === 'EXITING')) {
        f.state = 'ENTERING';
        f.x = -fishWidth(f) * 0.55;
        f.y = i === 0 ? 110 : 150;
        f.dir = 1;
        f.chewUntil = 0;
      } else if ((loc === 0 || loc === 3) && f.state !== 'HIDDEN' &&
                 nowMs > recallHoldUntil[i]) {
        f.state = 'HIDDEN';
      }
      serverLocs[i] = loc;
    }
  } catch (e) {
    document.getElementById('locText').textContent = '无法连接设备，请刷新页面';
  }
}
setInterval(pollStatus, 500);
pollStatus();

// ================= 网页端同款鱼缸动画循环 =================
function renderWebTank(now) {
  ctx.fillStyle = '#000';
  ctx.fillRect(0, 0, 240, 240);

  // 1. 底部 ASCII 摇曳水草
  ctx.font = 'bold 18px monospace';
  const weedCols = [60, 180];
  const weedColors = ['#00E5FF', '#00E676'];
  weedCols.forEach((cx, idx) => {
    ctx.fillStyle = weedColors[idx];
    for (let r = 0; r < 3; r++) {
      const sway = Math.sin(now / 300 + r * 0.9 + idx) * 4;
      ctx.fillText(r % 2 === 0 ? '(' : ')', cx + sway, 228 - r * 18);
    }
  });

  // 2. 蓝泡泡上升
  for (let i = wBubbles.length - 1; i >= 0; i--) {
    const b = wBubbles[i];
    b.y -= b.vy;
    b.x += Math.sin(now / 225 + b.phase) * 0.45;
    if (b.y < -10) { wBubbles.splice(i, 1); continue; }
    ctx.strokeStyle = '#00E5FF';
    ctx.lineWidth = 1.2;
    ctx.beginPath();
    ctx.arc(b.x, b.y, b.r, 0, Math.PI * 2);
    ctx.stroke();
  }

  // 3. 黄色颗粒食物下沉
  for (let i = wFoods.length - 1; i >= 0; i--) {
    const f = wFoods[i];
    f.y += f.vy;
    f.x += Math.sin(now / 240 + i) * 0.25;
    if (f.y > 234) { wFoods.splice(i, 1); continue; }
    ctx.fillStyle = f.col;
    ctx.font = `${f.ch === '*' ? '' : 'bold '}${f.sz}px monospace`;
    ctx.fillText(f.ch, f.x, f.y);
  }

  // 4. 两条网页小鱼各自独立游动、抢食（字符直接叠加，重叠处保持透明）
  for (const f of wFishes) {
    if (f.state === 'HIDDEN') continue;
    const fw = fishWidth(f);

    if (now > f.nextBubble && f.state === 'SWIMMING') {
      const rRoll = Math.random();
      const rad = rRoll < 0.55 ? 1.8 : (rRoll < 0.87 ? 3.5 : 5.5);
      wBubbles.push({
        x: f.dir === 1 ? f.x + fw + 4 : f.x - 4,
        y: f.y - 4,
        vy: 0.63,
        r: rad,
        phase: Math.random() * 6.28
      });
      f.nextBubble = now + 900 + Math.random() * 1400;
    }

    if (f.state === 'ENTERING') {
      f.dir = 1;
      f.x += 1.15;
      if (f.x >= 30) f.state = 'SWIMMING';
    } else if (f.state === 'EXITING') {
      f.dir = -1;
      f.x -= 1.10;
      if (f.x < -fw - 10) f.state = 'HIDDEN';
    } else if (f.state === 'SWIMMING') {
      if (wFoods.length > 0) {
        // 两条鱼各自找最近的鱼食，可能同时抢同一块，重叠部分自然透明
        let tf = wFoods[0];
        let best = 1e9;
        for (const fd of wFoods) {
          const d = Math.abs(fd.x - (f.x + fw / 2)) + Math.abs(fd.y - f.y);
          if (d < best) { best = d; tf = fd; }
        }
        const fishCenter = f.x + fw / 2;
        if (tf.x > fishCenter + 4) f.dir = 1;
        else if (tf.x < fishCenter - 4) f.dir = -1;
        f.x += f.dir * 0.94;
        f.y += Math.sign(tf.y - f.y) * 0.55;
        const headX = f.dir === 1 ? f.x + fw - 4 : f.x + 4;
        if (Math.abs(tf.x - headX) < 8 && Math.abs(tf.y - f.y) < 7) {
          const idx = wFoods.indexOf(tf);
          if (idx >= 0) wFoods.splice(idx, 1);
          f.chewUntil = now + 360;
        }
      } else {
        f.x += f.dir * 0.71;
        if (f.dir === 1 && f.x > 240 - fw - 6) f.dir = -1;
        if (f.dir === -1 && f.x < 6) f.dir = 1;
        f.y += Math.sin(now / 450) * 0.18;
      }
      f.y = Math.max(18, Math.min(204, f.y));
    }
    drawWebFish(f, now);
  }
  requestAnimationFrame(renderWebTank);
}
requestAnimationFrame(renderWebTank);

</script>
</body>
</html>
)rawliteral";

// ================= 9. Web 服务器路由配置 =================
String jsonEscape(const String& input) {
  String out = input;
  out.replace("\\", "\\\\");
  out.replace("\"", "\\\"");
  return out;
}

void setupWebServer() {
  if (webServerStarted) return;

  server.on("/", []() {
    server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    server.sendHeader("Pragma", "no-cache");
    server.sendHeader("Expires", "0");
    server.send_P(200, "text/html", INDEX_HTML);
  });
  server.on("/favicon.ico", []() { server.send(204); });
  server.onNotFound([]() {
    server.send_P(200, "text/html", INDEX_HTML);
  });

  // 扫描附近 Wi-Fi。AP 配网时保持热点在线，使用 AP_STA 模式扫描。
  server.on("/scan", []() {
    if (WiFi.getMode() == WIFI_AP) WiFi.mode(WIFI_AP_STA);
    int n = WiFi.scanNetworks(false, true);
    String json = "[";
    bool first = true;
    for (int i = 0; i < n; i++) {
      String s = WiFi.SSID(i);
      s.trim();
      if (s.length() == 0) continue;
      bool dup = false;
      for (int j = 0; j < i; j++) {
        if (WiFi.SSID(j) == WiFi.SSID(i)) {
          dup = true;
          break;
        }
      }
      if (dup) continue;
      if (!first) json += ",";
      first = false;
      json += "{\"ssid\":\"" + jsonEscape(s) + "\",\"rssi\":" +
              String(WiFi.RSSI(i)) + ",\"enc\":" +
              String((int)WiFi.encryptionType(i)) + "}";
    }
    json += "]";
    WiFi.scanDelete();
    server.send(200, "application/json", json);
  });

  // 清除保存的 Wi-Fi，重新开启 FishTank-C6 热点。
  server.on("/forget", []() {
    clearSavedWifi();
    WiFi.disconnect(false, true);
    startProvisioningAp();
    server.send(200, "application/json", "{\"ok\":true}");
  });

  // 网页提交 Wi-Fi 账号密码，连接成功后保存并启动鱼缸。
  server.on("/connect", []() {
    String ssid = server.arg("ssid");
    String pass = server.arg("pass");
    ssid.trim();
    String safeSsid = jsonEscape(ssid);
    if (ssid.length() == 0) {
      server.send(200, "application/json",
                  "{\"ok\":false,\"error\":\"empty ssid\"}");
      return;
    }

    bool ok = connectStaBlocking(ssid, pass, 15000);
    if (ok) {
      onWifiConnected(ssid, pass);
      String ipStr = WiFi.localIP().toString();
      String apIp = apRadioActive ? WiFi.softAPIP().toString() : "";
      server.send(200, "application/json",
                  "{\"ok\":true,\"ip\":\"" + ipStr + "\",\"apIp\":\"" +
                  apIp + "\",\"ssid\":\"" + safeSsid + "\"}");
    } else {
      WiFi.setAutoReconnect(false);
      WiFi.disconnect(false, false);
      if (!apRadioActive) {
        startProvisioningAp();
      } else {
        drawProvisioningScreen();
      }
      server.send(200, "application/json",
                  "{\"ok\":false,\"ssid\":\"" + safeSsid + "\"}");
    }
  });

  // 实时同步小鱼所在位置状态和网络状态。
  server.on("/status", []() {
    server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    server.sendHeader("Pragma", "no-cache");
    server.sendHeader("Expires", "0");
    bool staConnected = (WiFi.status() == WL_CONNECTED);
    String staSsid = staConnected ? WiFi.SSID() : "";
    String ipStr = staConnected ? WiFi.localIP().toString() : "";
    String apIp = apRadioActive ? WiFi.softAPIP().toString() : "";
    String json = "{\"loc1\":" + String((int)fish.loc) +
                  ",\"loc2\":" + String((int)orangeFish.loc) +
                  ",\"apMode\":" + String(provisioningMode ? "true" : "false") +
                  ",\"apActive\":" + String(apRadioActive ? "true" : "false") +
                  ",\"staConnected\":" + String(staConnected ? "true" : "false") +
                  ",\"connecting\":" +
                  String(wifiSetupState == WIFI_SETUP_CONNECTING ? "true" : "false") +
                  ",\"ip\":\"" + ipStr + "\",\"apIp\":\"" + apIp +
                  "\",\"ssid\":\"" + jsonEscape(staSsid) + "\"}";
    server.send(200, "application/json", json);
  });

  // 投喂按钮：撒在 240x240 屏幕中间偏左侧水面。
  server.on("/feed", []() {
    spawnFoodFromTop(100);
    server.send(200, "text/plain", "OK");
  });
  server.on("/recall1", []() {
    recallFishToWeb(fish);
    server.send(200, "text/plain", "OK");
  });
  server.on("/recall2", []() {
    recallFishToWeb(orangeFish);
    server.send(200, "text/plain", "OK");
  });
  server.on("/release1", []() {
    releaseFishToTft(fish, 0);
    server.send(200, "text/plain", "OK");
  });
  server.on("/release2", []() {
    releaseFishToTft(orangeFish, 1);
    server.send(200, "text/plain", "OK");
  });

  server.begin();
  webServerStarted = true;
  Serial.println("HTTP server started.");
}

void startFishTank() {
tft.fillScreen(ILI9341_BLACK);
tft.setTextWrap(false);
fishTankStarted = true;

resetFishState(fish, 30.0f, 100.0f, 1);
resetFishState(orangeFish, 165.0f, 150.0f, -1);
for (int i = 0; i < 2; i++) {
  memset(fishRender[i].mask, 0, sizeof(fishRender[i].mask));
  fishRender[i].valid = false;
  fishSpriteValid[i] = false;
}
dirtyCount = 0;
dirtyOverflow = false;
bannerDirty = false;

for (int i = 0; i < MAX_BUBBLES; i++) bubbles[i].active = false;
for (int i = 0; i < MAX_FOOD; i++) foods[i].active = false;
for (int i = 0; i < 2; i++) {
for (int j = 0; j < 3; j++) prevSway[i][j] = 0;
}

lastFeedTime = millis();
statusBanner = "";
bannerCleared = true;
}

// ================= 10. 初始化 =================
void setup() {
  Serial.begin(115200);
  delay(200);

  if (PIN_TFT_BL >= 0) {
    pinMode(PIN_TFT_BL, OUTPUT);
    digitalWrite(PIN_TFT_BL, HIGH);
  }
  pinMode(PIN_BOOT_BTN, INPUT_PULLUP);

  SPI.begin(PIN_TFT_SCLK, PIN_TFT_MISO, PIN_TFT_MOSI, PIN_TFT_CS);
  tft.init(240, 240);
  tft.setSPISpeed(TFT_SPI_HZ);
  tft.setRotation(2);   // 屏幕旋转 180 度
#if TFT_SELF_TEST
  tft.fillScreen(ILI9341_RED);
  delay(250);
  tft.fillScreen(ILI9341_GREEN);
  delay(250);
  tft.fillScreen(ILI9341_BLUE);
  delay(250);
#endif
  tft.fillScreen(ILI9341_BLACK);
  tft.setTextWrap(false);
  u8g2Tft.begin(tft);
  u8g2Tft.setFontMode(1);
  bannerCanvas.setTextWrap(false);
  bannerCanvas.fillScreen(FISH_KEY_COLOR);
  u8g2Banner.begin(bannerCanvas);
  u8g2Banner.setFontMode(1);

  fishCanvasBlue.setTextWrap(false);
  fishCanvasBlue.setFont(&FreeMonoBold12pt7b);
  fishCanvasOrange.setTextWrap(false);
  fishCanvasOrange.setFont(&FreeMonoBold9pt7b);
  boldGlyphCanvas.setTextWrap(false);
  boldGlyphCanvas.setFont(&FreeMonoBold12pt7b);
  regularGlyphCanvas.setTextWrap(false);
  regularGlyphCanvas.setFont(&FreeMono12pt7b);
  foodGlyphCanvas.setTextWrap(false);
  foodGlyphCanvas.setFont(&FreeMono9pt7b);
  buildScaledGlyph(regularGlyphCanvas, bubbleGlyphSmall, FreeMono12pt7b, 18, 'o', ILI9341_CYAN);
  buildScaledGlyph(regularGlyphCanvas, bubbleGlyphMed, FreeMono12pt7b, 18, 'o', ILI9341_CYAN);
  buildScaledGlyph(regularGlyphCanvas, bubbleGlyphLarge, FreeMono12pt7b, 18, 'o', ILI9341_CYAN);

  for (int i = 0; i < MAX_BUBBLES; i++) bubbles[i].active = false;
  for (int i = 0; i < MAX_FOOD; i++) foods[i].active = false;

  // 默认直连 223101；如果保存过其他网络则优先使用保存值。
  loadSavedWifi();
  connectSavedWifi();
}
// ================= 11. 底部 ASCII 水草 =================
void eraseSeaweedPrev() {
  int cols[] = {60, 180};
  for (int idx = 0; idx < 2; idx++) {
    for (int row = 0; row < 3; row++) {
      int yPos = SCREEN_H - 22 - (row * 18);
      tft.fillRect(cols[idx] + prevSway[idx][row] - 1, yPos - 1, 14, 23, ILI9341_BLACK);
    }
  }
}

void updateSeaweed(unsigned long t) {
  int cols[] = {60, 180};
  // 荧光绿 #39FF14 -> RGB565 0x3FE2，水草统一荧光绿
  const uint16_t seaweedGreen = 0x3FE2;
  for (int idx = 0; idx < 2; idx++) {
    for (int row = 0; row < 3; row++) {
      int newSway = sin((t / 300.0) + row * 0.9 + idx) * 4;
      if (newSway == prevSway[idx][row]) continue;
      int yPos = SCREEN_H - 22 - (row * 18);
      int oldX = cols[idx] + prevSway[idx][row];
      int newX = cols[idx] + newSway;
      addDirtyRect(min(oldX, newX) - 1, yPos - 1,
                   abs(newX - oldX) + 26, 26);
      prevSway[idx][row] = newSway;
    }
  }
}

void eraseBubblesPrev() {
}

void updateBubbles(unsigned long now) {
  for (int i = 0; i < MAX_BUBBLES; i++) {
    if (!bubbles[i].active) continue;
    int r = bubbles[i].radius;
    GFXcanvas16 *bc = bubbleGlyphFor(r);
    int bw = bc->width(), bh = bc->height();
    int oldX = bubbles[i].prevX;
    int oldY = bubbles[i].prevY;
    bubbles[i].y -= bubbles[i].vy;
    float swayAmp = (r >= 5) ? 0.30f : 0.55f;
    bubbles[i].x += sin(now / 225.0 + bubbles[i].phase) * swayAmp;
    if (bubbles[i].y < -12) {
      addDirtyRect(oldX - bw / 2 - 1, oldY - bh / 2 - 1, bw + 3, bh + 3);
      bubbles[i].active = false;
      continue;
    }
    int nx = (int)bubbles[i].x;
    int ny = (int)bubbles[i].y;
    if (nx != oldX || ny != oldY) {
      addDirtyRect(min(oldX, nx) - bw / 2 - 1, min(oldY, ny) - bh / 2 - 1,
                   abs(nx - oldX) + bw + 3, abs(ny - oldY) + bh + 3);
    }
    bubbles[i].prevX = nx;
    bubbles[i].prevY = ny;
  }
}

void eraseFoodsPrev() {
}

void updateFoods(unsigned long now) {
  for (int i = 0; i < MAX_FOOD; i++) {
    if (!foods[i].active) continue;
    int oldX = foods[i].prevX;
    int oldY = foods[i].prevY;
    foods[i].y += foods[i].vy;
    foods[i].x += sin(now / 240.0 + i) * 0.25;
    if (foods[i].y >= SCREEN_H - 6) {
      addDirtyRect(oldX - 1, oldY - 1,
                   FOOD_GLYPH_W + 2, FOOD_GLYPH_H + 2);
      foods[i].active = false;
      continue;
    }
    int fx = (int)foods[i].x;
    int fy = (int)foods[i].y;
    if (fx != oldX || fy != oldY) {
      addDirtyRect(min(oldX, fx) - 1, min(oldY, fy) - 1,
                   abs(fx - oldX) + FOOD_GLYPH_W + 2,
                   abs(fy - oldY) + FOOD_GLYPH_H + 2);
    }
    foods[i].prevX = fx;
    foods[i].prevY = fy;
  }
}
// ================= 12. BOOT 按键投喂 =================
void handleInput(unsigned long now) {
  if (digitalRead(PIN_BOOT_BTN) == LOW && (now - lastFeedTime > 260)) {
    spawnFoodFromTop(100);
    lastFeedTime = now;
  }
}

// 单条小鱼的运动状态机：巡游 / 抢食 / 游出 / 游入
void updateOneFish(Fish &f, unsigned long now, int &nx, int &ny, bool &mouthOpen) {
  mouthOpen = false;
  int fishW = f.spriteW;
  nx = (int)round(f.x);
  ny = (int)round(f.y);

  if (f.loc == LOC_WEB) return;

  if (f.loc == LOC_EXITING_TFT) {
    f.vx = f.dir * 2.40f * FISH_SPEED_SCALE;
    f.x += f.vx;
    nx = (int)round(f.x);
    ny = (int)round(f.y + sin(now / 360.0) * 2.0f);
    if ((f.dir == 1 && f.x > SCREEN_W + 4) ||
        (f.dir == -1 && f.x < -fishW - 4)) {
      f.loc = LOC_WEB;
    }
    return;
  }

  if (f.loc == LOC_ENTERING_TFT) {
    f.dir = 1;
    f.vx = ENTER_SLOW_VX;
    f.x += f.vx;
    nx = (int)round(f.x);
    ny = (int)round(f.y + sin(now / 360.0) * 2.0f);
    if (f.x >= 45.0f) f.loc = LOC_TFT;
    return;
  }

  // 吐泡泡状态机（两条鱼各自独立）
  if (now > f.nextBubbleTime) {
    if (f.bubblesLeftInBurst <= 0) {
      int roll = random(0, 100);
      if (roll < 45) f.bubblesLeftInBurst = 1;
      else if (roll < 85) f.bubblesLeftInBurst = 2;
      else f.bubblesLeftInBurst = 3;
    }
    emitOneBubble(f);
    f.bubblesLeftInBurst--;
    f.nextBubbleTime = now + ((f.bubblesLeftInBurst > 0) ? random(140, 240)
                                                         : random(1400, 2800));
  }

  // 找最近的一块鱼食
  float mouthX = (f.dir == 1) ? (f.x + fishW - 4.0f) : (f.x + 4.0f);
  float mouthY = f.y + 4.0f;
  int targetFood = -1;
  float bestScore = 9999.0f;
  for (int fi = 0; fi < MAX_FOOD; fi++) {
    if (!foods[fi].active) continue;
    float foodCX = foods[fi].x + 4.0f;
    float foodCY = foods[fi].y + 4.0f;
    float dxFromMouth = foodCX - mouthX;
    float dyFromMouth = foodCY - mouthY;
    float dist = sqrt(dxFromMouth * dxFromMouth + dyFromMouth * dyFromMouth);
    bool isAhead = ((f.dir == 1 && dxFromMouth >= -4.0f) ||
                    (f.dir == -1 && dxFromMouth <= 4.0f));
    float score = isAhead ? dist : (dist + 55.0f);
    if (score < bestScore) {
      bestScore = score;
      targetFood = fi;
    }
  }

  if (now < f.chewUntil) {
    unsigned long elapsed = 420 - (f.chewUntil - now);
    mouthOpen = ((elapsed / 105) % 2 == 1);
  }

  if (targetFood != -1) {
    f.wasChasing = true;
    f.searchPhase += 0.08f;
    float foodCX = foods[targetFood].x + 4.0f;
    float foodCY = foods[targetFood].y + 4.0f;
    float forwardDist = (f.dir == 1) ? (foodCX - mouthX) : (mouthX - foodCX);
    float distRaw = sqrt(pow(foodCX - mouthX, 2) + pow(foodCY - mouthY, 2));
    float desiredVx, desiredVy;
    float accelLerp = 0.16f;
    if (forwardDist < -4.0f) {
      bool nearWall = (f.dir == 1 && f.x + fishW >= SCREEN_W - 18) ||
                      (f.dir == -1 && f.x <= 18);
      if (forwardDist > -85.0f && !nearWall) {
        desiredVx = f.dir * 1.25f;
        float dodgeY = (foodCY > SCREEN_H / 2) ? (foodCY - 22.0f) : (foodCY + 14.0f);
        desiredVy = constrain((dodgeY - f.y) * 0.14f, -0.71f, 0.71f);
      } else {
        if (now > f.turnCooldown) {
          f.dir = -f.dir;
          f.turnCooldown = now + 380;
        }
        float turnSpeedX = (distRaw > 36.0f) ? SPRINT_MAX_VX : 0.86f;
        desiredVx = f.dir * turnSpeedX;
        desiredVy = constrain((foodCY - 4.0f - f.y) * 0.18f, -0.98f, 0.98f);
        accelLerp = 0.22f;
      }
    } else {
      float mouthOffsetX = (f.dir == 1) ? (fishW - 4.0f) : 4.0f;
      float desiredX = constrain(foodCX - mouthOffsetX, 4.0f,
                                 (float)(SCREEN_W - fishW - 4));
      float searchArcY = (distRaw > 28.0f) ? (sin(f.searchPhase) * 10.0f) : 0.0f;
      float desiredY = constrain(foodCY - 4.0f + searchArcY,
                                 (float)MIN_SWIM_Y, (float)MAX_SWIM_Y);
      bool isFarFromFood = (distRaw > 36.0f && now >= f.chewUntil);
      float maxSpeedX = isFarFromFood ? SPRINT_MAX_VX : EAT_SLOW_VX;
      float maxSpeedY = isFarFromFood ? 1.49f : 0.59f;
      accelLerp = isFarFromFood ? 0.24f : 0.16f;
      desiredVx = constrain((desiredX - f.x) * 0.22f, -maxSpeedX, maxSpeedX);
      desiredVy = constrain((desiredY - f.y) * 0.20f, -maxSpeedY, maxSpeedY);
      if (f.dir == 1 && desiredVx < 0.32f) desiredVx = 0.35f;
      if (f.dir == -1 && desiredVx > -0.32f) desiredVx = -0.35f;
    }
    // 抢食/冲刺同样统一降低 20% 游速
    desiredVx *= FISH_SPEED_SCALE;
    desiredVy *= FISH_SPEED_SCALE;
    f.vx += (desiredVx - f.vx) * accelLerp;
    f.vy += (desiredVy - f.vy) * accelLerp;
    f.x += f.vx;
    f.y += f.vy;
    if (f.x + fishW >= SCREEN_W - 4) {
      f.x = SCREEN_W - fishW - 4;
      if (f.dir == 1) f.dir = -1;
    } else if (f.x <= 4) {
      f.x = 4;
      if (f.dir == -1) f.dir = 1;
    }
    f.y = constrain(f.y, (float)MIN_SWIM_Y, (float)MAX_SWIM_Y);
    nx = (int)round(f.x);
    ny = (int)round(f.y);
    float newMouthX = (f.dir == 1) ? (f.x + fishW - 4.0f) : (f.x + 4.0f);
    float newMouthY = f.y + 4.0f;
    float mouthToFoodDist = sqrt(pow(foodCX - newMouthX, 2) +
                                 pow(foodCY - newMouthY, 2));
    if (mouthToFoodDist < 24.0f && now >= f.chewUntil) {
      mouthOpen = ((now / 130) % 2 == 0);
    }
    if (abs(foodCX - newMouthX) < 7.0f && abs(foodCY - newMouthY) < 7.0f) {
      addDirtyRect(foods[targetFood].prevX - 1, foods[targetFood].prevY - 1,
                   FOOD_GLYPH_W + 2, FOOD_GLYPH_H + 2);
      foods[targetFood].active = false;
      f.chewUntil = now + 420;
      mouthOpen = false;
    }
  } else {
    if (f.wasChasing) {
      f.wasChasing = false;
      f.targetY = random(max((int)f.y + 45, 130), MAX_SWIM_Y + 1);
      f.nextWanderTime = now + random(3200, 5200);
    } else if (now > f.nextWanderTime) {
      int zoneRoll = random(0, 10);
      if (zoneRoll < 2) f.targetY = random(MIN_SWIM_Y, 35);
      else if (zoneRoll < 5) f.targetY = random(180, MAX_SWIM_Y + 1);
      else f.targetY = random(MIN_SWIM_Y, MAX_SWIM_Y + 1);
      f.nextWanderTime = now + random(2600, 4800);
    }
    if (f.dir == 1 && (f.x + fishW) >= SCREEN_W - 6) {
      f.dir = -1;
    } else if (f.dir == -1 && f.x <= 6) {
      f.dir = 1;
    }
    if (f.y <= MIN_SWIM_Y + 2) {
      f.targetY = random(95, MAX_SWIM_Y + 1);
    } else if (f.y >= MAX_SWIM_Y - 2) {
      f.targetY = random(MIN_SWIM_Y, 120);
    }
    float desiredVx = f.dir * NORMAL_MAX_VX * FISH_SPEED_SCALE;
    float desiredVy = constrain((f.targetY - f.y) * 0.05f, -0.43f, 0.43f) *
                      FISH_SPEED_SCALE;
    f.vx += (desiredVx - f.vx) * 0.08f;
    f.vy += (desiredVy - f.vy) * 0.08f;
    f.x += f.vx;
    f.y += f.vy;
    f.x = constrain(f.x, 4.0f, (float)(SCREEN_W - fishW - 4));
    f.y = constrain(f.y, (float)MIN_SWIM_Y, (float)MAX_SWIM_Y);
    nx = (int)round(f.x);
    int bob = (int)round(sin(now / 360.0) * 2.5f);
    ny = constrain((int)round(f.y) + bob, MIN_SWIM_Y, MAX_SWIM_Y);
  }
}

// ================= 13. 主循环 =================
void loop() {
  unsigned long now = millis();
  if (webServerStarted) server.handleClient();
  handleApShutdown(now);
  handleWifiLoop(now);

  if (provisioningMode) {
    dirtyCount = 0;
    dirtyOverflow = false;
    delay(10);
    return;
  }
  if (!fishTankStarted) {
    dirtyCount = 0;
    dirtyOverflow = false;
    delay(10);
    return;
  }

  updateBanner(now);
  handleInput(now);

  // 状态栏变化时只登记顶部区域的脏矩形
  if (bannerDirty) {
    addBannerDirtyRects();
    bannerDirty = false;
  }

  // 更新场景元素，只登记脏矩形，不直接写屏
  updateSeaweed(now);
  updateBubbles(now);
  updateFoods(now);

  for (int i = 0; i < 2; i++) {
    Fish &f = *fishList[i];
    int oldNx = fishNx[i];
    int oldNy = fishNy[i];
    int oldW = fishScaledW[i];
    int oldH = fishScaledH[i];
    bool hadSprite = fishSpriteValid[i];

    int nx = (int)round(f.x);
    int ny = (int)round(f.y);
    bool mouthOpen = false;
    updateOneFish(f, now, nx, ny, mouthOpen);
    f.prevX = nx;
    f.prevY = ny;

    if (f.loc == LOC_WEB) {
      // 鱼已召回网页端：擦掉硬件屏上的旧精灵
      if (hadSprite) {
        addDirtyRect(oldNx - 1, oldNy - FISH_WIGGLE_OFF - 1,
                     oldW + 2, oldH + 2);
        fishSpriteValid[i] = false;
      }
      continue;
    }

    // 先把鱼按原字号画到全尺寸临时画布，再按 9:10 缩放到该鱼自己的精灵画布。
    GFXcanvas16 &cv = *fishCanvases[i];
    int fullW = (int)strlen(f.artRight) * f.cellW;
    int fullH = (f.cellW == FISH_CHAR_W) ? FISH_SPRITE_H : FISH2_SPRITE_H;
    int srcW = fullW + 2;
    int srcH = fullH + MAX_WIGGLE * 2;
    fishSourceCanvas.fillScreen(FISH_KEY_COLOR);
    drawFishSprite(fishSourceCanvas, 0, MAX_WIGGLE, f.dir, mouthOpen,
                   f.color, f.font, f.cellW, f.baseline, now);
    scaleCanvas(fishSourceCanvas, cv, srcW, srcH,
                FISH_SCALE_NUM, FISH_SCALE_DEN);
    int scaledW = min((int)cv.width(),
                      (srcW * FISH_SCALE_NUM + FISH_SCALE_DEN - 1) / FISH_SCALE_DEN);
    int scaledH = min((int)cv.height(),
                      (srcH * FISH_SCALE_NUM + FISH_SCALE_DEN - 1) / FISH_SCALE_DEN);

    fishScaledW[i] = scaledW;
    fishScaledH[i] = scaledH;
    fishNx[i] = nx;
    fishNy[i] = ny;
    fishSpriteValid[i] = true;

    // 旧位置和新位置都登记脏矩形，离屏合成时旧位置自然恢复成背景
    if (hadSprite) {
      addDirtyRect(oldNx - 1, oldNy - FISH_WIGGLE_OFF - 1,
                   oldW + 2, oldH + 2);
    }
    addDirtyRect(nx - 1, ny - FISH_WIGGLE_OFF - 1,
                 scaledW + 2, scaledH + 2);
  }

  // 所有脏矩形统一离屏合成后一次写屏，避免擦黑帧闪烁
  flushDirtyRects();
  // 目标约 60fps；比固定 16ms 延迟更平滑，眼睛更不容易感到闪烁。
  delay(5);
}
