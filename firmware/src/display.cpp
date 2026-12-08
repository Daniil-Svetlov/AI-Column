#include "display.h"

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <Preferences.h>

#include "config.h"

// ── Описание железа для LovyanGFX: ILI9341 + XPT2046 на общей шине SPI2 ──
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ILI9341 panel_;
  lgfx::Bus_SPI bus_;
  lgfx::Light_PWM light_;
  lgfx::Touch_XPT2046 touch_;

 public:
  LGFX() {
    {
      auto cfg = bus_.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = 40000000;
      cfg.freq_read = 16000000;
      cfg.spi_3wire = false;
      cfg.use_lock = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = PIN_TFT_SCK;
      cfg.pin_mosi = PIN_TFT_MOSI;
      cfg.pin_miso = PIN_TFT_MISO;
      cfg.pin_dc = PIN_TFT_DC;
      bus_.config(cfg);
      panel_.setBus(&bus_);
    }
    {
      auto cfg = panel_.config();
      cfg.pin_cs = PIN_TFT_CS;
      cfg.pin_rst = PIN_TFT_RST;
      cfg.pin_busy = -1;
      cfg.panel_width = 240;
      cfg.panel_height = 320;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      cfg.offset_rotation = 0;
      cfg.readable = false;  // SDO дисплея не подключён
      cfg.invert = false;
      cfg.rgb_order = false;
      cfg.dlen_16bit = false;
      cfg.bus_shared = true;  // шину делит тачскрин
      panel_.config(cfg);
    }
    {
      auto cfg = light_.config();
      cfg.pin_bl = PIN_TFT_LED;
      cfg.invert = false;
      cfg.freq = 44100;
      cfg.pwm_channel = 7;
      light_.config(cfg);
      panel_.setLight(&light_);
    }
    {
      auto cfg = touch_.config();
      cfg.x_min = 200;
      cfg.x_max = 3900;
      cfg.y_min = 200;
      cfg.y_max = 3900;
      cfg.pin_int = PIN_TOUCH_IRQ;
      cfg.bus_shared = true;
      cfg.offset_rotation = 0;
      cfg.spi_host = SPI2_HOST;
      cfg.freq = 1000000;
      cfg.pin_sclk = PIN_TFT_SCK;
      cfg.pin_mosi = PIN_TFT_MOSI;
      cfg.pin_miso = PIN_TFT_MISO;
      cfg.pin_cs = PIN_TOUCH_CS;
      touch_.config(cfg);
      panel_.setTouch(&touch_);
    }
    setPanel(&panel_);
  }
};

namespace ui {
namespace {

LGFX lcd;
LGFX_Sprite canvas(&lcd);

constexpr int W = 320, H = 240, TOP_H = 26, BOT_H = 40;
constexpr int MID_Y = TOP_H, MID_H = H - TOP_H - BOT_H;
constexpr int kMainCount = 3;   // главные экраны, между которыми свайп: циферблат, диалог, приложения
constexpr int kAppCount = 5;
constexpr int kModelRowH = 17, kModelRowFullH = 16;
constexpr int kTaskRowH = 17;
constexpr int kMaxModelRows = 5;
constexpr int kMaxTaskRows = 3;
constexpr int kNoteRows = 4;

// Змейка: поле и размеры клеток
constexpr int kCellPx = 9, kCols = 32, kRows = 15;
constexpr int kBoardX = 16, kBoardY = 4;
constexpr int kMaxSnake = kCols * kRows;

// Настройки
constexpr int kSettingRows = 4;
constexpr int kSetY0 = 22, kSetStep = 33;
const char* const kSettingLabels[kSettingRows] = {"Яркость", "Гаснуть через", "Скорость змейки", "Громкость"};
const char* const kDimLabels[4] = {"никогда", "30 с", "1 мин", "5 мин"};
const uint16_t kDimOpts[4] = {0, 30, 60, 300};  // секунды, 0 — никогда
const char* const kSpeedLabels[3] = {"медленно", "обычно", "быстро"};
const uint32_t kSpeedBase[3] = {240, 180, 130};  // мс на шаг змейки
constexpr uint8_t kDimLevel = 20;                // яркость при гашении

// ВАЖНО: цвета — uint32_t (RGB888). Обычный int LovyanGFX считает RGB565.
constexpr uint32_t COL_BG = 0x0E1116;
constexpr uint32_t COL_PANEL = 0x161B22;
constexpr uint32_t COL_TEXT = 0xECEFF4;
constexpr uint32_t COL_DIM = 0x8A93A3;
constexpr uint32_t COL_FAINT = 0x2C3440;
constexpr uint32_t COL_OK = 0x37C871;
constexpr uint32_t COL_BAD = 0xE5484D;
constexpr uint32_t COL_WARN = 0xF5A524;
constexpr uint32_t COL_USER = 0x9AA4B5;
constexpr uint32_t COL_AUTO = 0x5B8CFF;
constexpr uint32_t COL_BLACK = 0x000000;
constexpr uint32_t COL_WHITE = 0xFFFFFF;

const lgfx::IFont* F_SMALL = &fonts::efontJA_12;
const lgfx::IFont* F_TEXT = &fonts::efontJA_16;
const lgfx::IFont* F_BIG = &fonts::efontJA_24;

struct Rect {
  int x, y, w, h;
  bool hit(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

enum class Screen : uint8_t { Clock, Dialog, Apps, Games, Timer, Notes, Agents, Settings };
enum class Axis : uint8_t { None, H, V };
struct Item {
  String id;
  String name;
  uint32_t color;
  bool avail;
};
struct LocalTime {
  int hh, mm, ss, day, month, year, wday;
};
struct AppDef {
  Screen screen;
  const char* name;
  uint32_t color;
};

const AppDef kApps[kAppCount] = {
    {Screen::Games, "Змейка", 0x37C871},
    {Screen::Timer, "Таймер", 0xF5A524},
    {Screen::Notes, "Заметки", 0xE0875B},
    {Screen::Agents, "Модели", 0x5B8CFF},
    {Screen::Settings, "Настройки", 0x9AA4B5},
};

bool isMain(Screen s) { return s == Screen::Clock || s == Screen::Dialog || s == Screen::Apps; }

// Объявление заранее: функция описана ниже, а используется в градиенте
LocalTime localNow();

const char* const kWeekdays[7] = {"Воскресенье", "Понедельник", "Вторник", "Среда",
                                  "Четверг",     "Пятница",    "Суббота"};
const char* const kMonths[12] = {"января", "февраля", "марта",  "апреля",   "мая",    "июня",
                                 "июля",   "августа", "сентября", "октября", "ноября", "декабря"};

Status status_ = Status::Boot;
Screen screen_ = Screen::Clock;
String hint_;
bool wifi_ = false, server_ = false, batLow_ = false;
int rssi_ = 0, bat_ = -1;
uint8_t vol_ = VOLUME_DEFAULT;
std::vector<AgentChip> agents_;
String selected_ = "auto";
String answerName_, answerNote_;
uint32_t answerColor_ = COL_AUTO;
String userText_, replyText_;
std::vector<String> userLines_, replyLines_;
bool wrapDirty_ = true;
String toast_;
uint32_t toastColor_ = COL_WARN, toastUntil_ = 0;
float mic_ = 0, out_ = 0;
bool topDirty_ = true, botDirty_ = true, midDirty_ = true;
uint32_t lastMidDraw_ = 0;
int lastClockSec_ = -1;
std::vector<std::pair<Rect, String>> chipRects_;
const Rect volDownRect_{W - 78, H - BOT_H + 5, 36, BOT_H - 10};
const Rect volUpRect_{W - 39, H - BOT_H + 5, 36, BOT_H - 10};
bool spriteOk_ = false;

// навигация по приложениям
int appSel_ = 0;     // выбранная иконка в сетке
int selModel_ = 0;   // выбранная модель в списке
int selNote_ = 0;    // выбранная заметка
Touch pendingTouch_; // событие для main.cpp (выбор модели, громкость, запись заметки)

// задачи: демо-список до первого ответа сервера
std::vector<TaskItem> tasks_ = {
    {"Таймер", "через 5 мин"},
    {"Напоминание", "завтра 09:00"},
    {"Полить цветы", "сегодня"},
};
bool tasksFromServer_ = false;

// погода
bool weatherKnown_ = false;
int weatherTemp_ = 0, weatherCode_ = 0;
String weatherCity_;

// заметки
std::vector<String> notes_;

// таймер
uint32_t timerSetSec_ = 300;
bool timerRunning_ = false, timerDone_ = false;
int64_t timerLeftMs_ = 300000;
uint32_t timerLastMs_ = 0;
int timerShownSec_ = -1;

// часы
bool clockKnown_ = false;
int64_t clockEpoch_ = 0;   // unix-время на момент clockMark_
uint32_t clockMark_ = 0;   // millis() при синхронизации
int32_t clockTz_ = 0;      // смещение пояса, сек

// жесты
bool touching_ = false, moved_ = false, startedMid_ = false;
Axis axis_ = Axis::None;
int32_t touchStartX_ = 0, touchStartY_ = 0, touchLastX_ = 0, touchLastY_ = 0;

// прокрутка диалога
int scrollY_ = 0;
bool followBottom_ = true;
int contentH_ = 0;

// настройки и подсветка
int brightPct_ = 80;       // яркость, 10..100 %
int dimIdx_ = 1;           // индекс в kDimOpts
int speed_ = 1;            // индекс в kSpeedBase
int selRow_ = 0;           // выбранная строка настроек
int settingDir_[kSettingRows] = {1, 1, 1, 1};  // направление каждой строки: +1 или -1
uint8_t curBright_ = 255;  // что сейчас выставлено на подсветку
uint32_t lastActMs_ = 0;   // последнее действие пользователя или важное событие

uint8_t brightLevel() { return (uint8_t)(brightPct_ * 255 / 100); }

void savePrefs() {
  Preferences p;
  p.begin("ui", false);
  p.putUChar("bri", (uint8_t)brightPct_);
  p.putUChar("dim", (uint8_t)dimIdx_);
  p.putUChar("spd", (uint8_t)speed_);
  p.end();
}

// ── Цвета и градиент ──
uint32_t mixColor(uint32_t a, uint32_t b, float t) {
  if (t < 0) t = 0;
  if (t > 1) t = 1;
  uint32_t r = ((a >> 16) & 0xFF) * (1 - t) + ((b >> 16) & 0xFF) * t;
  uint32_t g = ((a >> 8) & 0xFF) * (1 - t) + ((b >> 8) & 0xFF) * t;
  uint32_t bl = (a & 0xFF) * (1 - t) + (b & 0xFF) * t;
  return (r << 16) | (g << 8) | bl;
}

// Фон по времени суток: верх и низ градиента
void dayPalette(int hour, uint32_t& top, uint32_t& bottom) {
  if (hour >= 23 || hour < 6) {        // ночь
    top = 0x0A0E2A;
    bottom = 0x1B1F4A;
  } else if (hour < 10) {              // утро
    top = 0x3B2F6B;
    bottom = 0xE0875B;
  } else if (hour < 17) {              // день
    top = 0x2C6FB7;
    bottom = 0x6FB8E8;
  } else if (hour < 21) {              // вечер
    top = 0x3A2352;
    bottom = 0xE0623A;
  } else {                             // поздний вечер
    top = 0x141535;
    bottom = 0x3A2C5C;
  }
}

// Градиент рисуем полосами по 4 пикселя (быстро и без лишней памяти)
void drawGradient() {
  uint32_t top, bottom;
  int hour = clockKnown_ ? localNow().hh : 12;
  dayPalette(hour, top, bottom);
  for (int y = 0; y < MID_H; y += 4) {
    uint32_t c = mixColor(top, bottom, (float)y / (MID_H - 1));
    canvas.fillRect(0, y, W, 4, c);
  }
}

// ── UTF-8 и перенос строк ──
int utf8Len(uint8_t c) {
  if (c < 0x80) return 1;
  if ((c >> 5) == 0x6) return 2;
  if ((c >> 4) == 0xE) return 3;
  if ((c >> 3) == 0x1E) return 4;
  return 1;
}

template <class G>
int fitBytes(G& g, const String& s, int maxW) {
  int i = 0, best = 0;
  while (i < (int)s.length()) {
    int n = utf8Len((uint8_t)s[i]);
    if (g.textWidth(s.substring(0, i + n)) > maxW) break;
    i += n;
    best = i;
  }
  return best > 0 ? best : utf8Len((uint8_t)s[0]);
}

template <class G>
std::vector<String> wrap(G& g, const String& text, int maxW) {
  std::vector<String> lines;
  String line;
  int i = 0, n = text.length();
  while (i < n) {
    int j = i;
    while (j < n && text[j] != ' ' && text[j] != '\n') j++;
    String word = text.substring(i, j);
    if (word.length()) {
      String trial = line.length() ? line + " " + word : word;
      if (g.textWidth(trial) <= maxW) {
        line = trial;
      } else {
        if (line.length()) lines.push_back(line);
        line = "";
        while (g.textWidth(word) > maxW) {
          int cut = fitBytes(g, word, maxW);
          lines.push_back(word.substring(0, cut));
          word = word.substring(cut);
        }
        line = word;
      }
    }
    if (j < n && text[j] == '\n') {
      lines.push_back(line);
      line = "";
    }
    i = j + 1;
  }
  if (line.length()) lines.push_back(line);
  return lines;
}

// Обрезает строку по ширине с многоточием. Шрифт на canvas должен быть уже выбран.
String clipText(const String& s, int maxW) {
  if (canvas.textWidth(s) <= maxW) return s;
  int n = fitBytes(canvas, s, maxW - canvas.textWidth("…"));
  return s.substring(0, n) + "…";
}

String agentName(const String& id) {
  if (id == "auto") return "Авто";
  for (auto& a : agents_)
    if (a.id == id) return a.name;
  return id;
}

uint32_t agentColor(const String& id) {
  for (auto& a : agents_)
    if (a.id == id) return a.color;
  return COL_AUTO;
}

uint32_t accentColor() { return selected_ == "auto" ? COL_AUTO : agentColor(selected_); }

const char* appName(Screen s) {
  for (auto& a : kApps)
    if (a.screen == s) return a.name;
  return "";
}

std::vector<Item> allItems() {
  std::vector<Item> v;
  v.push_back({"auto", "Авто", COL_AUTO, true});
  for (auto& a : agents_) v.push_back({a.id, a.name, a.color, a.available});
  return v;
}

// Строка модели на экране «Модели» (координаты экрана)
Rect agentRowRect(size_t i) { return Rect{4, MID_Y + 16 + (int)i * kModelRowH, W - 8, kModelRowFullH}; }

// Строки и кнопки настроек (координаты экрана)
Rect settingRowRect(int i) { return Rect{4, MID_Y + kSetY0 + i * kSetStep - 2, W - 8, 31}; }
Rect settingMinusRect(int i) { return Rect{228, MID_Y + kSetY0 + i * kSetStep + 1, 28, 26}; }
Rect settingPlusRect(int i) { return Rect{280, MID_Y + kSetY0 + i * kSetStep + 1, 28, 26}; }

// Ячейка приложения в сетке (координаты экрана). Сетка 3 колонки × 2 ряда.
Rect appCellRect(int i) {
  int col = i % 3, row = i / 3;
  return Rect{8 + col * 104, MID_Y + 4 + row * 88, 96, 80};
}

int appCellIndex(int x, int y) {
  for (int i = 0; i < kAppCount; i++)
    if (appCellRect(i).hit(x, y)) return i;
  return -1;
}

// ── Время ──
LocalTime localNow() {
  LocalTime t{0, 0, 0, 1, 1, 2000, 4};
  int64_t sec = clockEpoch_ + clockTz_ + (int64_t)((uint32_t)(millis() - clockMark_) / 1000);
  int64_t days = sec / 86400;
  int64_t rem = sec % 86400;
  t.hh = (int)(rem / 3600);
  t.mm = (int)((rem % 3600) / 60);
  t.ss = (int)(rem % 60);
  t.wday = (int)((days + 4) % 7);  // 1970-01-01 — четверг
  int64_t z = days + 719468;
  int64_t era = z / 146097;
  int64_t doe = z - era * 146097;
  int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int64_t y = yoe + era * 400;
  int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  int64_t mp = (5 * doy + 2) / 153;
  t.day = (int)(doy - (153 * mp + 2) / 5 + 1);
  t.month = (int)(mp < 10 ? mp + 3 : mp - 9);
  t.year = (int)(y + (t.month <= 2 ? 1 : 0));
  return t;
}

// ── Верхняя панель ──
void drawBattery(int x, int y) {
  if (bat_ < 0) {
    lcd.setFont(F_SMALL);
    lcd.setTextColor(COL_DIM, COL_PANEL);
    lcd.drawString("USB", x, y + 1);
    return;
  }
  uint32_t c = batLow_ ? COL_BAD : (bat_ < 30 ? COL_WARN : COL_OK);
  lcd.drawRect(x, y + 2, 20, 11, COL_DIM);
  lcd.fillRect(x + 20, y + 5, 2, 5, COL_DIM);
  int w = (bat_ * 16) / 100;
  if (w > 0) lcd.fillRect(x + 2, y + 4, w, 7, c);
  lcd.setFont(F_SMALL);
  lcd.setTextColor(COL_TEXT, COL_PANEL);
  lcd.drawString(String(bat_) + "%", x + 25, y + 1);
}

// Значок таймера в верхней панели: часы и оставшееся время, либо «готово».
// Рисуется, только если таймер запущен или уже сработал. Возвращает ширину занятой области.
int drawTimerBadge(int rightX) {
  if (!timerRunning_ && !timerDone_) return 0;
  int secs = (int)((timerLeftMs_ > 0 ? timerLeftMs_ : 0) + 999) / 1000;
  char buf[10];
  if (timerDone_) {
    snprintf(buf, sizeof(buf), "готово");
  } else {
    snprintf(buf, sizeof(buf), "%02d:%02d", secs / 60, secs % 60);
  }
  uint32_t c = timerDone_ ? COL_OK : COL_WARN;
  lcd.setFont(F_SMALL);
  int tw = lcd.textWidth(buf);
  int w = tw + 22;
  int x = rightX - w;
  // значок часов
  lcd.drawCircle(x + 7, 13, 5, c);
  lcd.drawLine(x + 7, 13, x + 7, 10, c);
  lcd.drawLine(x + 7, 13, x + 9, 14, c);
  // текст
  lcd.setTextColor(c, COL_PANEL);
  lcd.setTextDatum(textdatum_t::middle_left);
  lcd.drawString(buf, x + 15, 13);
  lcd.setTextDatum(textdatum_t::top_left);
  return w + 8;
}

void drawTop() {
  lcd.fillRect(0, 0, W, TOP_H, COL_PANEL);
  // слева — выбранный агент
  lcd.fillCircle(10, 13, 5, accentColor());
  lcd.setFont(F_TEXT);
  String name = agentName(selected_);
  if (lcd.textWidth(name) > 80) name = name.substring(0, fitBytes(lcd, name, 74)) + "…";
  lcd.setTextColor(COL_TEXT, COL_PANEL);
  lcd.drawString(name, 21, 5);
  // в центре: точки главных экранов или название приложения
  if (isMain(screen_)) {
    const int dotStep = 9;
    const int dotsW = (kMainCount - 1) * dotStep;
    const int dotX0 = (W - dotsW) / 2 - 16;
    for (int i = 0; i < kMainCount; i++) {
      bool on = i == (int)screen_;
      lcd.fillCircle(dotX0 + i * dotStep, 13, on ? 3 : 2, on ? COL_TEXT : COL_FAINT);
    }
  } else {
    lcd.setFont(F_SMALL);
    lcd.setTextDatum(textdatum_t::middle_center);
    lcd.setTextColor(COL_TEXT, COL_PANEL);
    lcd.drawString(appName(screen_), 150, 13);
    lcd.setTextDatum(textdatum_t::top_left);
  }
  // справа налево: батарея, громкость, сервер, Wi-Fi
  int x = W - 56;
  drawBattery(x, 5);
  x -= 48;
  lcd.fillRect(x, 9, 4, 7, COL_DIM);
  lcd.fillTriangle(x + 4, 9, x + 9, 4, x + 9, 20, COL_DIM);
  lcd.fillTriangle(x + 4, 16, x + 9, 20, x + 4, 9, COL_DIM);
  lcd.setFont(F_SMALL);
  lcd.setTextColor(COL_TEXT, COL_PANEL);
  lcd.drawString(String(vol_), x + 13, 6);
  x -= 16;
  lcd.fillCircle(x, 13, 4, server_ ? COL_OK : COL_BAD);
  x -= 26;
  int bars = !wifi_ ? 0 : (rssi_ > -55 ? 4 : rssi_ > -65 ? 3 : rssi_ > -75 ? 2 : 1);
  for (int i = 0; i < 4; i++) {
    int h = 3 + i * 3;
    lcd.fillRect(x + i * 5, 19 - h, 3, h, i < bars ? COL_TEXT : COL_FAINT);
  }
  // таймер — левее индикаторов сети, чтобы не перекрывать
  drawTimerBadge(x - 8);
  topDirty_ = false;
}

// ── Нижняя панель: агенты и громкость ──
void drawBottom() {
  int y = H - BOT_H;
  lcd.fillRect(0, y, W, BOT_H, COL_PANEL);
  chipRects_.clear();
  auto items = allItems();
  if (items.size() > 5) items.resize(5);
  int cw = (W - 84) / (int)items.size();
  for (size_t i = 0; i < items.size(); i++) {
    const Item& it = items[i];
    Rect r{4 + (int)i * cw, y + 5, cw - 4, BOT_H - 10};
    chipRects_.push_back({r, it.id});
    bool sel = it.id == selected_;
    if (sel) lcd.fillRoundRect(r.x, r.y, r.w, r.h, 8, it.color);
    else lcd.drawRoundRect(r.x, r.y, r.w, r.h, 8, it.avail ? it.color : COL_FAINT);
    lcd.setFont(F_TEXT);
    if (lcd.textWidth(it.name) > r.w - 6) lcd.setFont(F_SMALL);
    lcd.setTextColor(sel ? COL_BLACK : (it.avail ? COL_TEXT : COL_DIM));
    lcd.setTextDatum(textdatum_t::middle_center);
    lcd.drawString(it.name, r.x + r.w / 2, r.y + r.h / 2 + 1);
    lcd.setTextDatum(textdatum_t::top_left);
  }
  for (auto* r : {&volDownRect_, &volUpRect_}) {
    lcd.drawRoundRect(r->x, r->y, r->w, r->h, 8, COL_DIM);
    int cx = r->x + r->w / 2, cy = r->y + r->h / 2;
    lcd.fillRect(cx - 7, cy - 1, 14, 3, COL_TEXT);
    if (r == &volUpRect_) lcd.fillRect(cx - 1, cy - 7, 3, 14, COL_TEXT);
  }
  botDirty_ = false;
}

// ── Центральная область (через спрайт, координаты спрайта: y=0 — верх средней части) ──
void centerText(const String& s, int y, const lgfx::IFont* f, uint32_t c) {
  canvas.setFont(f);
  canvas.setTextColor(c);
  canvas.setTextDatum(textdatum_t::top_center);
  canvas.drawString(s, W / 2, y);
  canvas.setTextDatum(textdatum_t::top_left);
}

void drawCenteredBlock(const String& title, const String& sub, uint32_t titleColor) {
  canvas.setFont(F_BIG);
  auto lines = wrap(canvas, title, W - 24);
  int y = MID_H / 2 - (int)lines.size() * 14 - (sub.length() ? 12 : 0);
  for (auto& l : lines) {
    centerText(l, y, F_BIG, titleColor);
    y += 28;
  }
  if (sub.length()) {
    canvas.setFont(F_TEXT);
    for (auto& l : wrap(canvas, sub, W - 24)) {
      centerText(l, y + 4, F_TEXT, COL_DIM);
      y += 19;
    }
  }
}

void rewrap() {
  canvas.setFont(F_SMALL);
  userLines_ = userText_.length() ? wrap(canvas, String("Вы: ") + userText_, W - 16) : std::vector<String>{};
  canvas.setFont(F_TEXT);
  replyLines_ = replyText_.length() ? wrap(canvas, replyText_, W - 16) : std::vector<String>{};
  wrapDirty_ = false;
}

void drawConversation(int bottomReserve) {
  if (wrapDirty_) rewrap();
  const int lhUser = 15, lhReply = 20;
  int avail = MID_H - 8 - bottomReserve;
  contentH_ = (int)userLines_.size() * lhUser + (answerName_.length() ? 18 : 0) +
              (int)replyLines_.size() * lhReply;
  int maxScroll = max(0, contentH_ - avail);
  if (followBottom_) scrollY_ = maxScroll;
  scrollY_ = constrain(scrollY_, 0, maxScroll);
  if (scrollY_ >= maxScroll) followBottom_ = true;

  int y = 4 - scrollY_;
  canvas.setFont(F_SMALL);
  canvas.setTextColor(COL_USER);
  for (auto& l : userLines_) {
    if (y > -lhUser) canvas.drawString(l, 8, y);
    y += lhUser;
  }
  if (answerName_.length()) {
    if (y > -18) {
      canvas.fillCircle(12, y + 8, 4, answerColor_);
      canvas.setTextColor(answerColor_);
      String label = answerName_;
      if (answerNote_.length()) label += String(" · ") + answerNote_;
      canvas.drawString(label, 22, y + 2);
    }
    y += 18;
  }
  canvas.setFont(F_TEXT);
  canvas.setTextColor(COL_TEXT);
  for (auto& l : replyLines_) {
    if (y > -lhReply) canvas.drawString(l, 8, y);
    y += lhReply;
  }

  if (maxScroll > 0) {  // полоска прокрутки справа
    int barH = max(14, avail * avail / contentH_);
    int barY = 4 + (avail - barH) * scrollY_ / maxScroll;
    canvas.fillRect(W - 4, barY, 3, barH, COL_DIM);
  }
}

// Иконка погоды по коду WMO (open-meteo). Рисуется примитивами, без шрифтов.
void drawWeatherIcon(int cx, int cy, int code) {
  if (code == 0) {  // ясно
    canvas.fillCircle(cx, cy, 6, COL_WARN);
    for (int a = 0; a < 8; a++) {
      float an = a * 0.7854f;
      int x1 = cx + (int)(cosf(an) * 9), y1 = cy + (int)(sinf(an) * 9);
      int x2 = cx + (int)(cosf(an) * 12), y2 = cy + (int)(sinf(an) * 12);
      canvas.drawLine(x1, y1, x2, y2, COL_WARN);
    }
    return;
  }
  // облако
  canvas.fillCircle(cx - 4, cy + 2, 5, COL_WHITE);
  canvas.fillCircle(cx + 3, cy - 1, 7, COL_WHITE);
  canvas.fillCircle(cx + 9, cy + 3, 4, COL_WHITE);
  canvas.fillRect(cx - 4, cy + 2, 13, 5, COL_WHITE);
  if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) {  // дождь
    for (int i = 0; i < 3; i++) canvas.drawLine(cx - 3 + i * 5, cy + 10, cx - 5 + i * 5, cy + 14, COL_AUTO);
  } else if (code >= 71 && code <= 77) {  // снег
    for (int i = 0; i < 3; i++) canvas.fillCircle(cx - 3 + i * 5, cy + 12, 1, COL_WHITE);
  } else if (code >= 95) {  // гроза
    canvas.drawLine(cx + 2, cy + 8, cx - 1, cy + 12, COL_WARN);
    canvas.drawLine(cx - 1, cy + 12, cx + 3, cy + 12, COL_WARN);
    canvas.drawLine(cx + 3, cy + 12, cx, cy + 17, COL_WARN);
  }
}

// Виджет погоды: город, иконка, температура
void drawWeatherWidget(int x, int y, int w, int h) {
  canvas.fillRoundRect(x, y, w, h, 10, mixColor(COL_PANEL, COL_BLACK, 0.25f));
  canvas.setFont(F_SMALL);
  canvas.setTextColor(COL_DIM);
  canvas.setTextDatum(textdatum_t::top_left);
  String title = (weatherKnown_ && weatherCity_.length()) ? clipText(weatherCity_, w - 16) : String("Погода");
  canvas.drawString(title, x + 8, y + 6);
  if (!weatherKnown_) {
    canvas.setFont(F_TEXT);
    canvas.setTextColor(COL_TEXT);
    canvas.drawString("нет данных", x + 8, y + 26);
    return;
  }
  drawWeatherIcon(x + 22, y + 34, weatherCode_);
  canvas.setFont(F_BIG);
  canvas.setTextColor(COL_TEXT);
  canvas.drawString(String(weatherTemp_ > 0 ? "+" : "") + String(weatherTemp_) + "°", x + 48, y + 24);
}

// Виджет «Дальше»: первая задача
void drawTaskWidget(int x, int y, int w, int h) {
  canvas.fillRoundRect(x, y, w, h, 10, mixColor(COL_PANEL, COL_BLACK, 0.25f));
  canvas.setFont(F_SMALL);
  canvas.setTextColor(COL_DIM);
  canvas.setTextDatum(textdatum_t::top_left);
  canvas.drawString("Дальше", x + 8, y + 6);
  canvas.setFont(F_TEXT);
  canvas.setTextColor(COL_TEXT);
  if (tasks_.empty()) {
    canvas.drawString("нет задач", x + 8, y + 26);
    return;
  }
  canvas.drawString(clipText(tasks_[0].text, w - 16), x + 8, y + 26);
  canvas.setFont(F_SMALL);
  canvas.setTextColor(COL_DIM);
  canvas.drawString(tasks_[0].when, x + 8, y + h - 16);
}

// Главный экран: градиент, время, дата, виджеты погоды и задач
void drawClock() {
  drawGradient();

  String timeStr = "--:--", dateStr = "Нет времени";
  int sec = 0;
  if (clockKnown_) {
    LocalTime t = localNow();
    char buf[8];
    snprintf(buf, sizeof(buf), "%02d:%02d", t.hh, t.mm);
    timeStr = buf;
    dateStr = String(kWeekdays[t.wday]) + ", " + String(t.day) + " " + kMonths[t.month - 1];
    sec = t.ss;
  }

  // время крупно, с тенью для читаемости на градиенте
  canvas.setTextDatum(textdatum_t::top_center);
  canvas.setFont(&fonts::DejaVu56);
  canvas.setTextColor(0x000000);
  canvas.drawString(timeStr, W / 2 + 2, 4);
  canvas.setTextColor(COL_WHITE);
  canvas.drawString(timeStr, W / 2, 2);
  canvas.setTextDatum(textdatum_t::top_left);

  centerText(dateStr, 60, F_TEXT, COL_WHITE);

  // секундная шкала
  canvas.fillRoundRect(20, 82, W - 40, 3, 2, mixColor(COL_WHITE, COL_BLACK, 0.6f));
  int w = (W - 40) * sec / 60;
  if (w > 0) canvas.fillRoundRect(20, 82, w, 3, 2, COL_WHITE);

  drawWeatherWidget(12, 92, 146, 58);
  drawTaskWidget(162, 92, 146, 58);

  // агент и статус связи внизу
  String status = agentName(selected_) + " · " + (server_ ? "на связи" : "нет связи");
  canvas.setFont(F_SMALL);
  canvas.setTextDatum(textdatum_t::top_center);
  canvas.setTextColor(COL_WHITE);
  canvas.drawString(status, W / 2, 158);
  canvas.setTextDatum(textdatum_t::top_left);
}

// Иконки приложений, рисуются примитивами. cx, cy — центр в координатах спрайта.
void drawAppIcon(int i, int cx, int cy, uint32_t c) {
  switch (i) {
    case 0:  // змейка: три квадрата и «еда»
      canvas.fillRoundRect(cx - 16, cy, 10, 10, 3, c);
      canvas.fillRoundRect(cx - 5, cy, 10, 10, 3, mixColor(c, COL_BLACK, 0.3f));
      canvas.fillRoundRect(cx + 6, cy, 10, 10, 3, mixColor(c, COL_BLACK, 0.6f));
      canvas.fillCircle(cx + 12, cy - 8, 3, COL_BAD);
      break;
    case 1:  // таймер: циферблат и стрелка
      canvas.drawCircle(cx, cy + 2, 14, c);
      canvas.drawCircle(cx, cy + 2, 13, c);
      canvas.drawLine(cx, cy + 2, cx, cy - 6, c);
      canvas.drawLine(cx, cy + 2, cx + 7, cy + 5, c);
      canvas.fillRect(cx - 4, cy - 17, 8, 4, c);
      break;
    case 2:  // заметки: листок с строками
      canvas.drawRoundRect(cx - 13, cy - 15, 26, 30, 4, c);
      for (int k = 0; k < 3; k++) canvas.fillRect(cx - 8, cy - 7 + k * 7, 16, 2, c);
      break;
    case 3:  // модели: три кружка
      canvas.fillCircle(cx - 7, cy + 2, 8, COL_OK);
      canvas.fillCircle(cx + 7, cy + 2, 8, COL_AUTO);
      canvas.fillCircle(cx, cy - 5, 7, COL_WARN);
      break;
    case 4:  // настройки: ползунки
      for (int k = 0; k < 3; k++) {
        int y = cy - 10 + k * 10;
        canvas.fillRect(cx - 15, y, 30, 2, c);
        canvas.fillCircle(cx - 6 + k * 6, y + 1, 3, c);
      }
      break;
  }
}

// Сетка приложений, как на телефоне
void drawApps() {
  for (int i = 0; i < kAppCount; i++) {
    int col = i % 3, row = i / 3;
    int x = 8 + col * 104, y = 4 + row * 88, w = 96, h = 80;
    bool sel = i == appSel_;
    if (sel) {
      canvas.fillRoundRect(x, y, w, h, 12, COL_PANEL);
      canvas.drawRoundRect(x, y, w, h, 12, kApps[i].color);
    }
    drawAppIcon(i, x + w / 2, y + 28, kApps[i].color);
    canvas.setFont(F_SMALL);
    canvas.setTextDatum(textdatum_t::top_center);
    canvas.setTextColor(sel ? COL_TEXT : COL_DIM, sel ? COL_PANEL : COL_BG);
    canvas.drawString(kApps[i].name, x + w / 2, y + 58);
  }
  canvas.setTextDatum(textdatum_t::top_left);
}

// Экран «Модели»: сверху модели, снизу задачи
void drawAgents() {
  canvas.setTextDatum(textdatum_t::top_left);
  canvas.setFont(F_SMALL);
  canvas.setTextColor(COL_DIM, COL_BG);
  canvas.drawString("Модели", 8, 2);

  auto items = allItems();
  if ((int)items.size() > kMaxModelRows) items.resize(kMaxModelRows);
  for (size_t i = 0; i < items.size(); i++) {
    const Item& it = items[i];
    int y = 16 + (int)i * kModelRowH;
    bool sel = it.id == selected_;
    bool cursor = (int)i == selModel_;
    uint32_t bg = sel ? COL_PANEL : COL_BG;
    if (sel) canvas.fillRoundRect(4, y, W - 8, kModelRowFullH, 6, COL_PANEL);
    if (cursor) canvas.drawRoundRect(4, y, W - 8, kModelRowFullH, 6, COL_TEXT);
    canvas.fillCircle(14, y + kModelRowFullH / 2, 4, it.color);

    canvas.setFont(F_SMALL);
    canvas.setTextDatum(textdatum_t::middle_left);
    canvas.setTextColor(it.avail ? COL_TEXT : COL_DIM, bg);
    canvas.drawString(it.name, 24, y + kModelRowFullH / 2);

    canvas.setTextDatum(textdatum_t::middle_right);
    canvas.setTextColor(it.avail ? COL_OK : COL_BAD, bg);
    canvas.drawString(it.avail ? "доступна" : "нет", W - 12, y + kModelRowFullH / 2);
  }

  // задачи
  canvas.setTextDatum(textdatum_t::top_left);
  canvas.setFont(F_SMALL);
  canvas.setTextColor(COL_DIM, COL_BG);
  canvas.drawString(tasksFromServer_ ? "Задачи" : "Задачи (демо)", 8, 106);

  if (tasks_.empty()) {
    canvas.setTextColor(COL_DIM, COL_BG);
    canvas.drawString("нет задач", 8, 122);
  }
  for (size_t j = 0; j < tasks_.size() && (int)j < kMaxTaskRows; j++) {
    int y = 122 + (int)j * kTaskRowH;
    canvas.setFont(F_SMALL);
    canvas.setTextDatum(textdatum_t::top_left);
    canvas.setTextColor(COL_TEXT, COL_BG);
    canvas.drawString(clipText(tasks_[j].text, 200), 8, y);
    canvas.setTextDatum(textdatum_t::top_right);
    canvas.setTextColor(COL_DIM, COL_BG);
    canvas.drawString(tasks_[j].when, W - 8, y);
  }
  canvas.setTextDatum(textdatum_t::top_left);
}

void drawRoundBtn(int x, int y, int w, int h, bool plus) {
  canvas.drawRoundRect(x, y, w, h, 8, COL_DIM);
  int cx = x + w / 2, cy = y + h / 2;
  canvas.fillRect(cx - 7, cy - 2, 14, 4, COL_TEXT);
  if (plus) canvas.fillRect(cx - 2, cy - 7, 4, 14, COL_TEXT);
}

// Текущее значение строки настроек
String settingValue(int i) {
  switch (i) {
    case 0: return String(brightPct_) + "%";
    case 1: return String(kDimLabels[dimIdx_]);
    case 2: return String(kSpeedLabels[speed_]);
    default: return String(vol_) + "%";
  }
}

// Настройки: у каждой строки своя стрелка направления
void drawSettings() {
  canvas.setTextDatum(textdatum_t::top_left);
  canvas.setFont(F_TEXT);
  canvas.setTextColor(COL_DIM, COL_BG);
  canvas.drawString("Настройки", 10, 2);

  for (int i = 0; i < kSettingRows; i++) {
    int y = kSetY0 + i * kSetStep;
    bool sel = i == selRow_;
    uint32_t bg = sel ? COL_PANEL : COL_BG;
    if (sel) canvas.fillRoundRect(4, y - 2, W - 8, 31, 6, COL_PANEL);

    canvas.setFont(F_SMALL);
    canvas.setTextDatum(textdatum_t::top_left);
    canvas.setTextColor(COL_DIM, bg);
    canvas.drawString(kSettingLabels[i], 12, y);

    canvas.setFont(F_TEXT);
    canvas.setTextColor(COL_TEXT, bg);
    canvas.drawString(settingValue(i), 12, y + 12);

    drawRoundBtn(228, y + 1, 28, 26, false);
    drawRoundBtn(280, y + 1, 28, 26, true);

    // стрелка направления: вверх или вниз
    int cx = 268, cy = y + 14;
    if (settingDir_[i] > 0) canvas.fillTriangle(cx - 6, cy + 4, cx + 6, cy + 4, cx, cy - 4, COL_OK);
    else canvas.fillTriangle(cx - 6, cy - 4, cx + 6, cy - 4, cx, cy + 4, COL_OK);
  }

  canvas.setFont(F_SMALL);
  canvas.setTextColor(COL_DIM, COL_BG);
  canvas.drawString("HOME — шаг · удержать HOME — направление", 10, 158);
}

// Заметки: список с сервера. Пустой список — подсказка, как записать.
void drawNotes() {
  canvas.setTextDatum(textdatum_t::top_left);
  canvas.setFont(F_TEXT);
  canvas.setTextColor(COL_DIM, COL_BG);
  canvas.drawString("Заметки", 10, 2);

  if (notes_.empty()) {
    centerText("Заметок пока нет", 60, F_TEXT, COL_TEXT);
    centerText("HOME — записать голосом", 86, F_SMALL, COL_DIM);
    centerText("или скажи: запиши заметку ...", 104, F_SMALL, COL_DIM);
    canvas.setFont(F_SMALL);
    canvas.setTextDatum(textdatum_t::top_left);
    canvas.setTextColor(COL_DIM, COL_BG);
    canvas.drawString("назад — стрелка влево", 10, 158);
    return;
  }

  int first = selNote_ >= kNoteRows ? selNote_ - kNoteRows + 1 : 0;
  for (int r = 0; r < kNoteRows; r++) {
    int i = first + r;
    if (i >= (int)notes_.size()) break;
    int y = 24 + r * 32;
    bool sel = i == selNote_;
    uint32_t bg = sel ? COL_PANEL : COL_BG;
    if (sel) canvas.fillRoundRect(6, y, W - 12, 28, 6, COL_PANEL);
    canvas.setFont(F_SMALL);
    canvas.setTextDatum(textdatum_t::top_left);
    canvas.setTextColor(sel ? COL_TEXT : COL_DIM, bg);
    canvas.drawString(clipText(notes_[i], W - 30), 14, y + 8);
  }
  canvas.setFont(F_SMALL);
  canvas.setTextDatum(textdatum_t::top_left);
  canvas.setTextColor(COL_DIM, COL_BG);
  canvas.drawString("HOME — записать · назад — стрелка влево", 10, 158);
}

// Таймер: большие цифры, полоска прогресса, подсказка
void drawTimer() {
  int64_t left = timerLeftMs_ > 0 ? timerLeftMs_ : 0;
  int secs = (int)((left + 999) / 1000);
  char buf[8];
  snprintf(buf, sizeof(buf), "%02d:%02d", secs / 60, secs % 60);

  canvas.setTextDatum(textdatum_t::top_center);
  canvas.setFont(&fonts::DejaVu56);
  canvas.setTextColor(timerDone_ ? COL_OK : (timerRunning_ ? COL_TEXT : COL_DIM));
  canvas.drawString(buf, W / 2, 16);
  canvas.setTextDatum(textdatum_t::top_left);

  const char* stateText;
  if (timerDone_) stateText = "Время вышло";
  else if (timerRunning_) stateText = "Идёт";
  else if (left < (int64_t)timerSetSec_ * 1000) stateText = "На паузе";
  else stateText = "Установи время";
  centerText(stateText, 84, F_TEXT, COL_TEXT);

  // полоска прогресса
  int barW = W - 40;
  float frac = timerSetSec_ > 0 ? (float)left / ((float)timerSetSec_ * 1000.0f) : 0;
  canvas.fillRoundRect(20, 116, barW, 6, 3, COL_FAINT);
  int w = (int)(barW * frac);
  if (w > 0) canvas.fillRoundRect(20, 116, w, 6, 3, timerDone_ ? COL_OK : COL_WARN);

  String hintText;
  if (timerDone_) hintText = "HOME — сброс";
  else if (timerRunning_) hintText = "HOME — пауза";
  else hintText = "вверх/вниз — минуты · HOME — старт";
  centerText(hintText, 138, F_SMALL, COL_DIM);
  centerText("назад — стрелка влево", 158, F_SMALL, COL_DIM);
}

// ── Змейка ──
enum class GameState : uint8_t { Ready, Running, Paused, Over };
struct Cell {
  int8_t x, y;
};
struct SnakeGame {
  Cell body[kMaxSnake];
  int len = 0;
  int dx = 1, dy = 0, nextDx = 1, nextDy = 0;
  Cell food{-1, -1};
  int score = 0, best = 0;
  GameState state = GameState::Ready;
  uint32_t lastTick = 0;
};
SnakeGame game_;

bool snakeHas(int x, int y) {
  for (int i = 0; i < game_.len; i++)
    if (game_.body[i].x == x && game_.body[i].y == y) return true;
  return false;
}

void spawnFood() {
  for (int tries = 0; tries < 300; tries++) {
    int x = (int)random(kCols), y = (int)random(kRows);
    if (!snakeHas(x, y)) {
      game_.food = Cell{(int8_t)x, (int8_t)y};
      return;
    }
  }
  game_.food = Cell{-1, -1};  // свободных клеток не осталось
}

// Новая игра. start=true — сразу в движение, false — ждём первой команды.
void gameReset(bool start) {
  game_.len = 3;
  for (int i = 0; i < game_.len; i++)
    game_.body[i] = Cell{(int8_t)(kCols / 2 - i), (int8_t)(kRows / 2)};
  game_.dx = game_.nextDx = 1;
  game_.dy = game_.nextDy = 0;
  game_.score = 0;
  game_.state = start ? GameState::Running : GameState::Ready;
  game_.lastTick = millis();
  spawnFood();
}

void gameOver() {
  game_.state = GameState::Over;
  if (game_.score > game_.best) game_.best = game_.score;
  midDirty_ = true;
}

// Один шаг змейки
void gameStep() {
  game_.dx = game_.nextDx;
  game_.dy = game_.nextDy;
  int nx = game_.body[0].x + game_.dx;
  int ny = game_.body[0].y + game_.dy;
  if (nx < 0 || nx >= kCols || ny < 0 || ny >= kRows) {
    gameOver();
    return;
  }
  bool eat = nx == game_.food.x && ny == game_.food.y;
  int limit = eat ? game_.len : game_.len - 1;  // хвост уходит, если не едим
  for (int i = 0; i < limit; i++)
    if (game_.body[i].x == nx && game_.body[i].y == ny) {
      gameOver();
      return;
    }
  if (eat && game_.len < kMaxSnake) game_.len++;
  for (int i = game_.len - 1; i > 0; i--) game_.body[i] = game_.body[i - 1];
  game_.body[0] = Cell{(int8_t)nx, (int8_t)ny};
  if (eat) {
    game_.score++;
    spawnFood();
  }
  midDirty_ = true;
}

void drawGames() {
  const int bx = kBoardX, by = kBoardY;
  const int bw = kCols * kCellPx, bh = kRows * kCellPx;

  // поле
  canvas.fillRoundRect(bx - 3, by - 3, bw + 6, bh + 6, 6, COL_PANEL);
  canvas.fillRect(bx, by, bw, bh, COL_BG);

  // еда
  if (game_.food.x >= 0)
    canvas.fillCircle(bx + game_.food.x * kCellPx + kCellPx / 2, by + game_.food.y * kCellPx + kCellPx / 2, 3,
                      COL_BAD);

  // змейка: голова ярче, хвост темнее
  for (int i = game_.len - 1; i >= 0; i--) {
    uint32_t c = i == 0 ? COL_OK : mixColor(COL_OK, COL_BLACK, 0.35f);
    canvas.fillRect(bx + game_.body[i].x * kCellPx + 1, by + game_.body[i].y * kCellPx + 1, kCellPx - 2,
                    kCellPx - 2, c);
  }

  // строка счёта и подсказка
  canvas.setFont(F_SMALL);
  canvas.setTextDatum(textdatum_t::top_left);
  canvas.setTextColor(COL_TEXT, COL_BG);
  canvas.drawString(String("Счёт ") + String(game_.score) + "   Рекорд " + String(game_.best), 16, bh + by + 6);

  const char* msg = "";
  switch (game_.state) {
    case GameState::Ready: msg = "стрелка или HOME — старт · влево — назад"; break;
    case GameState::Running: msg = "HOME — пауза · удержать HOME — назад"; break;
    case GameState::Paused: msg = "Пауза · HOME — продолжить · влево — назад"; break;
    case GameState::Over: msg = "HOME — заново · влево — назад"; break;
  }
  canvas.setTextColor(COL_DIM, COL_BG);
  canvas.drawString(msg, 16, bh + by + 20);

  // окно-подсказка поверх поля
  if (game_.state != GameState::Running) {
    const char* title = game_.state == GameState::Over     ? "Конец игры"
                        : game_.state == GameState::Paused ? "Пауза"
                                                           : "Змейка";
    String sub = game_.state == GameState::Over     ? String("счёт ") + String(game_.score)
                 : game_.state == GameState::Ready ? String("стрелки — управление")
                                                   : String("");
    canvas.fillRoundRect(bx + 40, by + 40, bw - 80, 52, 8, COL_PANEL);
    canvas.setTextDatum(textdatum_t::top_center);
    canvas.setFont(F_TEXT);
    canvas.setTextColor(COL_TEXT, COL_PANEL);
    canvas.drawString(title, bx + bw / 2, by + 46);
    if (sub.length()) {
      canvas.setFont(F_SMALL);
      canvas.setTextColor(COL_DIM, COL_PANEL);
      canvas.drawString(sub, bx + bw / 2, by + 70);
    }
    canvas.setTextDatum(textdatum_t::top_left);
  }
}

// Слушаю
void drawListening() {
  int cx = W / 2, cy = MID_H / 2 - 14;
  float lvl = mic_ < 1e-5f ? 0 : (20.f * log10f(mic_) + 50.f) / 40.f;
  lvl = lvl < 0 ? 0 : (lvl > 1 ? 1 : lvl);
  uint32_t c = accentColor();
  canvas.fillCircle(cx, cy, 30 + (int)(lvl * 26), COL_FAINT);
  canvas.fillCircle(cx, cy, 30, c);
  canvas.fillRoundRect(cx - 7, cy - 16, 14, 22, 7, COL_WHITE);  // микрофон
  canvas.drawArc(cx, cy - 2, 13, 11, 0, 180, COL_WHITE);
  canvas.fillRect(cx - 1, cy + 11, 3, 6, COL_WHITE);
  centerText("Слушаю…", cy + 60, F_BIG, COL_TEXT);
  if (hint_.length()) centerText(hint_, cy + 88, F_SMALL, COL_DIM);
}

// Думаю
void drawThinking(uint32_t now) {
  if (wrapDirty_) rewrap();
  canvas.setTextColor(COL_USER);
  int y = 6;
  for (size_t i = 0; i < userLines_.size() && i < 3; i++, y += 15) {
    canvas.setFont(F_SMALL);
    canvas.drawString(userLines_[i], 8, y);
  }
  int cx = W / 2, cy = MID_H / 2 + 10;
  int a = (now / 4) % 360;
  canvas.drawArc(cx, cy, 26, 21, a, a + 100, answerColor_);
  canvas.drawArc(cx, cy, 26, 21, a + 180, a + 280, answerColor_);
  String who = answerName_.length() ? answerName_ + " думает…" : String("Думаю…");
  centerText(who, cy + 36, F_TEXT, COL_TEXT);
  if (answerNote_.length()) centerText(answerNote_, cy + 56, F_SMALL, COL_DIM);
}

// Волна при озвучке
void drawWave(uint32_t now) {
  int n = 24, bw = 8, gap = 4, x0 = (W - n * (bw + gap)) / 2, base = MID_H - 3;
  float lvl = out_ < 1e-5f ? 0 : (20.f * log10f(out_) + 45.f) / 40.f;
  lvl = lvl < 0 ? 0 : (lvl > 1 ? 1 : lvl);
  for (int i = 0; i < n; i++) {
    float wob = 0.5f + 0.5f * sinf(now / 90.0f + i * 0.9f);
    int h = 2 + (int)(lvl * 11 * wob);
    canvas.fillRect(x0 + i * (bw + gap), base - h, bw, h, answerColor_);
  }
}

void drawMiddle() {
  uint32_t now = millis();
  canvas.fillScreen(COL_BG);
  switch (status_) {
    case Status::Boot:
    case Status::Connecting:
      drawCenteredBlock(hint_.length() ? hint_ : "Подключаюсь…", "", COL_TEXT);
      break;
    case Status::Offline:
      drawCenteredBlock("Нет связи", hint_, COL_WARN);
      break;
    case Status::Sleep:
      drawCenteredBlock("Заряди меня", "Аккумулятор разряжен — колонка засыпает", COL_BAD);
      break;
    case Status::Listening:
      drawListening();
      break;
    case Status::Thinking:
      drawThinking(now);
      break;
    case Status::Speaking:
      drawConversation(16);
      drawWave(now);
      break;
    case Status::Idle:
      switch (screen_) {
        case Screen::Clock:
          drawClock();
          break;
        case Screen::Dialog:
          if (!userText_.length() && !replyText_.length())
            drawCenteredBlock("Нажми и говори", "SW1 — говорить · SW2 — другой агент", COL_TEXT);
          else
            drawConversation(0);
          break;
        case Screen::Apps:
          drawApps();
          break;
        case Screen::Games:
          drawGames();
          break;
        case Screen::Timer:
          drawTimer();
          break;
        case Screen::Notes:
          drawNotes();
          break;
        case Screen::Agents:
          drawAgents();
          break;
        case Screen::Settings:
          drawSettings();
          break;
      }
      break;
  }
  if (now < toastUntil_ && toast_.length()) {
    canvas.setFont(F_TEXT);
    auto lines = wrap(canvas, toast_, W - 40);
    int h = (int)lines.size() * 19 + 10;
    int y = MID_H - h - 4;
    canvas.fillRoundRect(10, y, W - 20, h, 8, toastColor_);
    int ly = y + 5;
    for (auto& l : lines) {
      centerText(l, ly, F_TEXT, COL_BLACK);
      ly += 19;
    }
  }
  canvas.pushSprite(0, MID_Y);
  midDirty_ = false;
}

bool animating() {
  bool game = screen_ == Screen::Games && status_ == Status::Idle && game_.state == GameState::Running;
  return game || status_ == Status::Listening || status_ == Status::Thinking || status_ == Status::Speaking ||
         (toastUntil_ && millis() < toastUntil_ + 100);
}

// ── Таймер ──
void timerReset() {
  timerRunning_ = false;
  timerDone_ = false;
  timerLeftMs_ = (int64_t)timerSetSec_ * 1000;
  timerShownSec_ = -1;
}

// Минуты вверх/вниз, только когда таймер не идёт
void timerAdjust(int minutes) {
  if (timerRunning_) return;
  int s = (int)timerSetSec_ + minutes * 60;
  if (s < 60) s = 60;
  if (s > 7200) s = 7200;
  timerSetSec_ = s;
  timerReset();
  midDirty_ = true;
}

void timerToggle() {
  if (timerDone_) {
    timerReset();
  } else if (timerRunning_) {
    timerRunning_ = false;  // пауза
  } else {
    if (timerLeftMs_ <= 0) timerLeftMs_ = (int64_t)timerSetSec_ * 1000;
    timerRunning_ = true;
    timerLastMs_ = millis();
  }
  midDirty_ = true;
  topDirty_ = true;
}

// Считает время, работает и когда экран таймера не открыт
void timerTick(uint32_t now) {
  if (!timerRunning_) return;
  timerLeftMs_ -= (int64_t)(now - timerLastMs_);
  timerLastMs_ = now;
  if (timerLeftMs_ <= 0) {
    timerLeftMs_ = 0;
    timerRunning_ = false;
    timerDone_ = true;
    toast("Таймер готов!", COL_OK, 5000);
    midDirty_ = true;
    topDirty_ = true;
    return;
  }
  int secs = (int)((timerLeftMs_ + 999) / 1000);
  if (secs != timerShownSec_) {  // перерисовываем только при смене секунды
    timerShownSec_ = secs;
    topDirty_ = true;  // значок в верхней панели
    if (screen_ == Screen::Timer) midDirty_ = true;
  }
}

void calibrate(Preferences& prefs) {
  uint16_t cal[8];
  lcd.fillScreen(COL_BG);
  lcd.setFont(F_TEXT);
  lcd.setTextColor(COL_TEXT, COL_BG);
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.drawString("Калибровка тачскрина", W / 2, H / 2 - 12);
  lcd.setFont(F_SMALL);
  lcd.drawString("коснись стрелок в углах по очереди", W / 2, H / 2 + 12);
  lcd.setTextDatum(textdatum_t::top_left);
  lcd.calibrateTouch(cal, COL_WHITE, COL_BG, 18);
  prefs.putBytes("tcal", cal, sizeof(cal));
  lcd.fillScreen(COL_BG);
}

// Первый запуск: предлагаем калибровку, но не блокируемся, если тач не подключён.
bool offerCalibration() {
  lcd.fillScreen(COL_BG);
  lcd.setFont(F_TEXT);
  lcd.setTextColor(COL_TEXT, COL_BG);
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.drawString("Коснись экрана —", W / 2, H / 2 - 22);
  lcd.drawString("откалибруем тачскрин", W / 2, H / 2);
  lcd.setFont(F_SMALL);
  lcd.setTextColor(COL_DIM, COL_BG);
  lcd.drawString("SW1 — пропустить (потом: держи SW2 при включении)", W / 2, H / 2 + 30);
  lcd.setTextDatum(textdatum_t::top_left);
  uint32_t t0 = millis();
  while (millis() - t0 < 10000) {
    int32_t x, y;
    if (lcd.getTouch(&x, &y)) {
      while (lcd.getTouch(&x, &y)) delay(10);
      return true;
    }
    if (digitalRead(PIN_BTN_TALK) == LOW) break;
    delay(20);
  }
  lcd.fillScreen(COL_BG);
  return false;
}

void setScreen(Screen s) {
  if (s == screen_) return;
  if (screen_ == Screen::Games && game_.state == GameState::Running) game_.state = GameState::Paused;
  screen_ = s;
  if (s == Screen::Games && game_.state == GameState::Over) gameReset(false);
  if (s == Screen::Clock) lastClockSec_ = -1;
  topDirty_ = midDirty_ = true;
}

void backToApps() { setScreen(Screen::Apps); }

void openApp(int i) {
  appSel_ = i;
  if (kApps[i].screen == Screen::Notes) selNote_ = 0;
  if (kApps[i].screen == Screen::Agents) selModel_ = 0;
  setScreen(kApps[i].screen);
}

// Управление змейкой: задать направление, запрет разворота на 180°
void steer(int dx, int dy) {
  if (game_.state == GameState::Over || game_.state == GameState::Paused) return;
  if (game_.state == GameState::Ready) {
    game_.state = GameState::Running;
    game_.lastTick = millis();
  }
  if (dx == -game_.dx && dy == -game_.dy) return;
  game_.nextDx = dx;
  game_.nextDy = dy;
}

// Экран сетки приложений: стрелки двигают выбор, HOME открывает
void appsKey(Key k) {
  midDirty_ = true;
  switch (k) {
    case Key::Left:
      if (appSel_ % 3 > 0) appSel_--;
      break;
    case Key::Right:
      if (appSel_ % 3 < 2 && appSel_ + 1 < kAppCount) appSel_++;
      break;
    case Key::Up:
      if (appSel_ >= 3) appSel_ -= 3;
      break;
    case Key::Down:
      if (appSel_ + 3 < kAppCount) appSel_ += 3;
      break;
    case Key::Home:
      openApp(appSel_);
      break;
    case Key::HomeLong:
      goHome();
      break;
  }
}

// Змейка: стрелки управляют, в ожидании и паузе ← возвращает в приложения
void gameKey(Key k) {
  bool running = game_.state == GameState::Running;
  switch (k) {
    case Key::Left:
      if (running) steer(-1, 0);
      else backToApps();
      break;
    case Key::Right:
      steer(1, 0);
      break;
    case Key::Up:
      steer(0, -1);
      break;
    case Key::Down:
      steer(0, 1);
      break;
    case Key::Home:
      if (game_.state == GameState::Running) {
        game_.state = GameState::Paused;
      } else if (game_.state == GameState::Paused) {
        game_.state = GameState::Running;
        game_.lastTick = millis();
      } else {
        gameReset(true);
      }
      break;
    case Key::HomeLong:
      backToApps();
      return;
  }
  midDirty_ = true;
}

// Таймер: минуты вверх/вниз, HOME — старт, пауза или сброс
void timerKey(Key k) {
  midDirty_ = true;
  switch (k) {
    case Key::Up:
      timerAdjust(1);
      break;
    case Key::Down:
      timerAdjust(-1);
      break;
    case Key::Left:
      backToApps();
      break;
    case Key::Home:
      timerToggle();
      break;
    case Key::HomeLong:
      backToApps();
      break;
    case Key::Right:
      break;
  }
}

// Заметки: выбор стрелками, HOME запускает запись голосом
void notesKey(Key k) {
  midDirty_ = true;
  switch (k) {
    case Key::Up:
      if (selNote_ > 0) selNote_--;
      break;
    case Key::Down:
      if (selNote_ + 1 < (int)notes_.size()) selNote_++;
      break;
    case Key::Left:
      backToApps();
      break;
    case Key::Home: {
      Touch t;
      t.ev = TouchEvent::NoteRecord;
      pendingTouch_ = t;
      break;
    }
    case Key::HomeLong:
      backToApps();
      break;
    case Key::Right:
      break;
  }
}

// Модели: выбор стрелками, HOME — сделать выбранную моделью
void agentsKey(Key k) {
  midDirty_ = true;
  int n = (int)allItems().size();
  if (n > kMaxModelRows) n = kMaxModelRows;
  if (selModel_ >= n) selModel_ = n - 1;
  switch (k) {
    case Key::Up:
      if (selModel_ > 0) selModel_--;
      break;
    case Key::Down:
      if (selModel_ + 1 < n) selModel_++;
      break;
    case Key::Left:
      backToApps();
      break;
    case Key::Home: {
      auto items = allItems();
      if (selModel_ < (int)items.size()) {
        Touch t;
        t.ev = TouchEvent::SelectAgent;
        t.agentId = items[selModel_].id;
        pendingTouch_ = t;
      }
      break;
    }
    case Key::HomeLong:
      backToApps();
      break;
    case Key::Right:
      break;
  }
}

// Может ли строка сделать шаг в направлении d (у яркости и громкости есть границы)
bool canStep(int row, int d) {
  if (row == 0) {
    int v = brightPct_ + 10 * d;
    return v >= 10 && v <= 100;
  }
  if (row == 3) {
    int v = (int)vol_ + 10 * d;
    return v >= 0 && v <= 100;
  }
  return true;  // у гашения и скорости границ нет, они циклические
}

// Шаг строки в её текущем направлении. У края направление разворачивается само.
TouchEvent stepSetting(int row) {
  int d = settingDir_[row];
  if (!canStep(row, d)) {
    d = -d;
    settingDir_[row] = d;
  }
  midDirty_ = true;
  switch (row) {
    case 0:
      brightPct_ += 10 * d;
      savePrefs();
      return TouchEvent::None;
    case 1:
      dimIdx_ = (dimIdx_ + d + 4) % 4;
      savePrefs();
      return TouchEvent::None;
    case 2:
      speed_ = (speed_ + d + 3) % 3;
      savePrefs();
      return TouchEvent::None;
    default:
      return d > 0 ? TouchEvent::VolumeUp : TouchEvent::VolumeDown;
  }
}

// Тап по «−» или «+»: шаг в заданную сторону, если есть куда идти
TouchEvent tapStep(int row, int d) {
  if (!canStep(row, d)) return TouchEvent::None;
  settingDir_[row] = d;
  return stepSetting(row);
}

// Настройки: ↑ ↓ выбирают строку, HOME — шаг, удержание HOME — направление, ← — назад
void settingsKey(Key k) {
  midDirty_ = true;
  switch (k) {
    case Key::Up:
      selRow_ = (selRow_ + kSettingRows - 1) % kSettingRows;
      break;
    case Key::Down:
      selRow_ = (selRow_ + 1) % kSettingRows;
      break;
    case Key::Left:
      backToApps();
      break;
    case Key::Home: {
      TouchEvent ev = stepSetting(selRow_);
      if (ev != TouchEvent::None) {
        Touch t;
        t.ev = ev;
        pendingTouch_ = t;
      }
      break;
    }
    case Key::HomeLong:
      settingDir_[selRow_] = -settingDir_[selRow_];
      toast(String(kSettingLabels[selRow_]) + (settingDir_[selRow_] > 0 ? ": вверх" : ": вниз"), COL_OK, 1000);
      break;
    case Key::Right:
      break;
  }
}

// Короткий тап (без движения): что он означает
Touch tapAt(int x, int y, bool inMiddle) {
  Touch r;
  for (auto& cr : chipRects_)
    if (cr.first.hit(x, y)) {
      r.ev = TouchEvent::SelectAgent;
      r.agentId = cr.second;
      return r;
    }
  if (volDownRect_.hit(x, y)) {
    r.ev = TouchEvent::VolumeDown;
    return r;
  }
  if (volUpRect_.hit(x, y)) {
    r.ev = TouchEvent::VolumeUp;
    return r;
  }
  if (!inMiddle) return r;

  bool idle = status_ == Status::Idle;
  if (idle && screen_ == Screen::Apps) {
    int i = appCellIndex(x, y);
    if (i >= 0) openApp(i);
    return r;
  }
  if (idle && screen_ == Screen::Timer) {
    timerToggle();
    return r;
  }
  if (idle && screen_ == Screen::Notes) {
    r.ev = TouchEvent::NoteRecord;
    return r;
  }
  if (idle && screen_ == Screen::Games) return r;  // игра управляется стрелками

  if (idle && screen_ == Screen::Agents) {
    auto items = allItems();
    for (size_t i = 0; i < items.size() && (int)i < kMaxModelRows; i++)
      if (agentRowRect(i).hit(x, y)) {
        r.ev = TouchEvent::SelectAgent;
        r.agentId = items[i].id;
        return r;
      }
    return r;
  }
  if (idle && screen_ == Screen::Settings) {
    for (int i = 0; i < kSettingRows; i++) {
      if (settingMinusRect(i).hit(x, y)) {
        selRow_ = i;
        r.ev = tapStep(i, -1);
        return r;
      }
      if (settingPlusRect(i).hit(x, y)) {
        selRow_ = i;
        r.ev = tapStep(i, 1);
        return r;
      }
      if (settingRowRect(i).hit(x, y)) {
        selRow_ = i;
        midDirty_ = true;
        return r;
      }
    }
    return r;
  }
  bool talkOk = status_ == Status::Listening || status_ == Status::Thinking || status_ == Status::Speaking ||
                (idle && (screen_ == Screen::Clock || screen_ == Screen::Dialog));
  if (talkOk) r.ev = TouchEvent::Talk;
  return r;
}

}  // namespace

// ── Кнопки навигации ──
void key(Key k) {
  lastActMs_ = millis();
  if (status_ != Status::Idle) {
    if (k == Key::Up) scrollBy(-40);
    else if (k == Key::Down) scrollBy(40);
    return;
  }
  switch (screen_) {
    case Screen::Clock:
    case Screen::Dialog:
      switch (k) {
        case Key::Up: scrollBy(-40); break;
        case Key::Down: scrollBy(40); break;
        case Key::Left: prevScreen(); break;
        case Key::Right: nextScreen(); break;
        case Key::Home:
        case Key::HomeLong: goHome(); break;
      }
      break;
    case Screen::Apps: appsKey(k); break;
    case Screen::Games: gameKey(k); break;
    case Screen::Timer: timerKey(k); break;
    case Screen::Notes: notesKey(k); break;
    case Screen::Agents: agentsKey(k); break;
    case Screen::Settings: settingsKey(k); break;
  }
}

uint32_t parseColor(const char* hex, uint32_t fallback) {
  if (!hex) return fallback;
  if (*hex == '#') hex++;
  if (strlen(hex) != 6) return fallback;
  char* end = nullptr;
  uint32_t v = strtoul(hex, &end, 16);
  return (end && *end == 0) ? v : fallback;
}

void begin(bool forceCalibrate) {
  randomSeed(micros());
  lcd.init();
  lcd.setRotation(1);
  lcd.fillScreen(COL_BG);
  canvas.setColorDepth(16);
  canvas.setPsram(true);
  spriteOk_ = canvas.createSprite(W, MID_H) != nullptr;
  if (!spriteOk_) {
    canvas.setColorDepth(8);
    canvas.setPsram(false);
    spriteOk_ = canvas.createSprite(W, MID_H) != nullptr;
  }
  Preferences prefs;
  prefs.begin("ui", false);
  brightPct_ = prefs.getUChar("bri", 80);
  dimIdx_ = prefs.getUChar("dim", 1) % 4;
  speed_ = prefs.getUChar("spd", 1) % 3;
  uint16_t cal[8];
  if (!forceCalibrate && prefs.getBytesLength("tcal") == sizeof(cal)) {
    prefs.getBytes("tcal", cal, sizeof(cal));
    lcd.setTouchCalibrate(cal);
  } else if (forceCalibrate || offerCalibration()) {
    calibrate(prefs);
  }
  prefs.end();

  curBright_ = brightLevel();
  lcd.setBrightness(curBright_);
  gameReset(false);
  timerReset();

  lcd.setFont(F_BIG);
  lcd.setTextColor(COL_TEXT, COL_BG);
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.drawString("AI-Column", W / 2, H / 2 - 20);
  lcd.setFont(F_SMALL);
  lcd.setTextColor(COL_DIM, COL_BG);
  lcd.drawString("прошивка " FW_VERSION, W / 2, H / 2 + 8);
  lcd.setTextDatum(textdatum_t::top_left);
}

void bootMessage(const String& line) {
  lcd.fillRect(0, H / 2 + 24, W, 24, COL_BG);
  lcd.setFont(F_TEXT);
  lcd.setTextColor(COL_TEXT, COL_BG);
  lcd.setTextDatum(textdatum_t::top_center);
  lcd.drawString(line, W / 2, H / 2 + 26);
  lcd.setTextDatum(textdatum_t::top_left);
}

void setClock(uint32_t epochSec, int32_t tzOffsetSec) {
  clockEpoch_ = epochSec;
  clockMark_ = millis();
  clockTz_ = tzOffsetSec;
  clockKnown_ = true;
  midDirty_ = true;
}

void setTasks(const std::vector<TaskItem>& list) {
  tasks_ = list;
  tasksFromServer_ = true;
  midDirty_ = true;
}

void setWeather(int tempC, int code, const String& city) {
  weatherKnown_ = true;
  weatherTemp_ = tempC;
  weatherCode_ = code;
  weatherCity_ = city;
  midDirty_ = true;
}

void setNotes(const std::vector<String>& list) {
  notes_ = list;
  if (selNote_ >= (int)notes_.size()) selNote_ = notes_.empty() ? 0 : (int)notes_.size() - 1;
  midDirty_ = true;
}

// Таймер с сервера (голосом): запускаем сразу
void startTimer(uint32_t seconds) {
  if (seconds < 1) return;
  if (seconds > 7200) seconds = 7200;
  timerSetSec_ = seconds;
  timerLeftMs_ = (int64_t)seconds * 1000;
  timerRunning_ = true;
  timerDone_ = false;
  timerLastMs_ = millis();
  timerShownSec_ = -1;
  toast("Таймер: " + String(seconds / 60) + " мин", COL_WARN, 2500);
  midDirty_ = true;
  topDirty_ = true;
}

void setStatus(Status s, const String& hint) {
  if ((status_ == Status::Speaking || status_ == Status::Thinking) && s == Status::Idle) {
    if (wrapDirty_) rewrap();
    int userH = (int)userLines_.size() * 15 + (answerName_.length() ? 18 : 0);
    scrollY_ = max(0, userH - 4);  // ответ показываем с начала
    followBottom_ = false;
  }
  if (s == Status::Listening && screen_ != Screen::Dialog) {
    screen_ = Screen::Dialog;  // новый вопрос — показываем диалог
    topDirty_ = true;
  }
  if (s != Status::Idle) lastActMs_ = millis();  // во время работы экран не гасим
  if (s != status_ || hint != hint_) midDirty_ = true;
  if (status_ == Status::Boot && s != Status::Boot) topDirty_ = botDirty_ = true;
  status_ = s;
  hint_ = hint;
}

void setWifi(bool connected, int rssi) {
  int bars = rssi > -55 ? 4 : rssi > -65 ? 3 : rssi > -75 ? 2 : 1;
  int oldBars = rssi_ > -55 ? 4 : rssi_ > -65 ? 3 : rssi_ > -75 ? 2 : 1;
  if (connected != wifi_ || bars != oldBars) topDirty_ = true;
  wifi_ = connected;
  rssi_ = rssi;
  midDirty_ = midDirty_ || screen_ == Screen::Settings;
}

void setServer(bool connected) {
  if (connected != server_) topDirty_ = true;
  server_ = connected;
}

void setBattery(int percent, bool low) {
  if (percent != bat_ || low != batLow_) topDirty_ = true;
  bat_ = percent;
  batLow_ = low;
}

void setVolume(uint8_t v) {
  if (v != vol_) {
    topDirty_ = true;
    midDirty_ = true;
  }
  vol_ = v;
}

void setAgents(const std::vector<AgentChip>& list) {
  agents_ = list;
  topDirty_ = botDirty_ = midDirty_ = true;
}

void setSelectedAgent(const String& id) {
  if (id != selected_) topDirty_ = botDirty_ = midDirty_ = true;
  selected_ = id;
}

void setAnswering(const String& name, uint32_t color, const String& note) {
  answerName_ = name;
  answerColor_ = color;
  answerNote_ = note;
  midDirty_ = wrapDirty_ = true;
}

void setUserText(const String& text) {
  userText_ = text;
  followBottom_ = true;
  midDirty_ = wrapDirty_ = true;
}

void appendReply(const String& text) {
  replyText_ += text;
  if (replyText_.length() > 1500) {
    int cut = replyText_.indexOf(' ', replyText_.length() - 1200);
    replyText_ = "…" + replyText_.substring(cut > 0 ? cut : replyText_.length() - 1200);
  }
  midDirty_ = wrapDirty_ = true;
}

void clearConversation() {
  userText_ = "";
  replyText_ = "";
  answerName_ = "";
  answerNote_ = "";
  scrollY_ = 0;
  followBottom_ = true;
  midDirty_ = wrapDirty_ = true;
}

void toast(const String& text, uint32_t color, uint32_t ms) {
  toast_ = text;
  toastColor_ = color;
  toastUntil_ = millis() + ms;
  midDirty_ = true;
}

void setLevels(float mic, float out) {
  mic_ = mic;
  out_ = out;
}

// Подсветкой управляет сам экран по настройкам.
// Оставлено для совместимости: уровень 0 гасит экран перед сном.
void setBacklight(uint8_t level) {
  if (level == 0) {
    lcd.setBrightness(0);
    curBright_ = 0;
  }
}

void scrollBy(int dy) {
  bool convo = (status_ == Status::Idle && screen_ == Screen::Dialog) || status_ == Status::Speaking;
  if (!convo) return;
  scrollY_ += dy;
  followBottom_ = false;
  midDirty_ = true;
}

void nextScreen() {
  if (status_ != Status::Idle || !isMain(screen_)) return;
  int n = (int)screen_ + 1;
  if (n < kMainCount) setScreen((Screen)n);
}

void prevScreen() {
  if (status_ != Status::Idle || !isMain(screen_)) return;
  int n = (int)screen_ - 1;
  if (n >= 0) setScreen((Screen)n);
}

void goHome() {
  if (status_ == Status::Idle) setScreen(Screen::Clock);
}

Touch loop() {
  uint32_t now = millis();

  // событие для main.cpp (выбор модели, громкость из настроек, запись заметки)
  if (pendingTouch_.ev != TouchEvent::None) {
    Touch t = pendingTouch_;
    pendingTouch_ = Touch();
    return t;
  }

  timerTick(now);

  if (status_ != Status::Boot) {
    if (topDirty_) drawTop();
    if (botDirty_) drawBottom();

    // шаг змейки по таймеру: скорость из настроек, плюс ускорение от очков
    if (screen_ == Screen::Games && status_ == Status::Idle && game_.state == GameState::Running) {
      uint32_t penalty = (uint32_t)game_.score * 4u;
      if (penalty > 90u) penalty = 90u;
      uint32_t interval = kSpeedBase[speed_] - penalty;
      if (now - game_.lastTick >= interval) {
        game_.lastTick = now;
        gameStep();
      }
    }

    if (status_ == Status::Idle && screen_ == Screen::Clock && clockKnown_) {
      int s = localNow().ss;  // обновляем циферблат раз в секунду
      if (s != lastClockSec_) {
        lastClockSec_ = s;
        midDirty_ = true;
      }
    }
    bool due = now - lastMidDraw_ >= (animating() ? 50u : 250u);
    if (spriteOk_ && (midDirty_ || (animating() && due))) {
      drawMiddle();
      lastMidDraw_ = now;
    }
    if (toastUntil_ && now > toastUntil_ + 100) {
      toastUntil_ = 0;
      midDirty_ = true;
    }
  }

  // подсветка: обычная яркость из настроек, при простое — гашение
  {
    uint8_t want = brightLevel();
    if (status_ == Status::Idle && dimIdx_ != 0 && now - lastActMs_ > kDimOpts[dimIdx_] * 1000UL) want = kDimLevel;
    if (want != curBright_) {
      lcd.setBrightness(want);
      curBright_ = want;
    }
  }

  static uint32_t lastTouchPoll = 0;
  if (now - lastTouchPoll < 16) return Touch{};
  lastTouchPoll = now;

  int32_t x, y;
  bool pressed = lcd.getTouch(&x, &y);
  bool convoScroll = (status_ == Status::Idle && screen_ == Screen::Dialog) || status_ == Status::Speaking;
  bool swipeOk = status_ == Status::Idle && isMain(screen_);

  if (pressed && !touching_) {
    touching_ = true;
    moved_ = false;
    axis_ = Axis::None;
    touchStartX_ = touchLastX_ = x;
    touchStartY_ = touchLastY_ = y;
    startedMid_ = y >= MID_Y && y < MID_Y + MID_H;
    lastActMs_ = now;
  } else if (pressed && touching_) {
    int dx = x - touchStartX_, dy = y - touchStartY_;
    if (!moved_ && (abs(dx) > 8 || abs(dy) > 8)) {
      moved_ = true;
      axis_ = abs(dx) > abs(dy) ? Axis::H : Axis::V;
    }
    if (moved_ && startedMid_ && axis_ == Axis::V && convoScroll) {
      scrollY_ -= (y - touchLastY_);
      followBottom_ = false;
      midDirty_ = true;
    }
    touchLastX_ = x;
    touchLastY_ = y;
  } else if (!pressed && touching_) {
    touching_ = false;
    if (!moved_) return tapAt(touchStartX_, touchStartY_, startedMid_);
    if (axis_ == Axis::H && startedMid_ && swipeOk) {
      int dx = touchLastX_ - touchStartX_;
      if (abs(dx) > 50) {
        int next = (int)screen_ + (dx < 0 ? 1 : -1);
        if (next >= 0 && next < kMainCount) setScreen((Screen)next);
      }
    }
  }
  return Touch{};
}

}  // namespace ui