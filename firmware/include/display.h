// Экран ILI9341 320×240 + тач XPT2046 (LovyanGFX). Интерфейс колонки.
#pragma once
#include <Arduino.h>

#include <vector>

namespace ui {

struct AgentChip {
  String id;
  String name;
  uint32_t color;  // 0xRRGGBB
  bool available;
};

// Задача или напоминание для экрана «Модели и задачи»
struct TaskItem {
  String text;  // что сделать
  String when;  // когда, например "через 5 мин"
};

enum class Status : uint8_t { Boot, Connecting, Offline, Idle, Listening, Thinking, Speaking, Sleep };

// NoteRecord — пользователь хочет записать заметку голосом (обрабатывает main.cpp)
enum class TouchEvent : uint8_t { None, Talk, SelectAgent, VolumeUp, VolumeDown, NoteRecord };
struct Touch {
  TouchEvent ev = TouchEvent::None;
  String agentId;
};

// Кнопки навигации: экран решает, что они делают
enum class Key : uint8_t { Up, Down, Left, Right, Home, HomeLong };

// forceCalibrate — заново откалибровать тачскрин (держать SW2 при включении)
void begin(bool forceCalibrate);
void bootMessage(const String& line);

void setStatus(Status s, const String& hint = "");
void setWifi(bool connected, int rssi);
void setServer(bool connected);
void setBattery(int percent, bool low);  // -1 — АКБ нет
void setVolume(uint8_t v);
void setAgents(const std::vector<AgentChip>& list);
void setSelectedAgent(const String& id);  // "auto" или id агента
void setAnswering(const String& name, uint32_t color, const String& note = "");
void setUserText(const String& text);
void appendReply(const String& text);
void clearConversation();
void toast(const String& text, uint32_t color, uint32_t ms = 2500);
void setLevels(float mic, float out);
void setBacklight(uint8_t level);  // 0..255

// Текущее время: unix-секунды и смещение пояса (сек). Вызывать при welcome.
void setClock(uint32_t epochSec, int32_t tzOffsetSec);

// Задачи с сервера. До первого вызова показываются демо-задачи из кода.
void setTasks(const std::vector<TaskItem>& list);

// Погода: температура, код погоды (WMO из open-meteo), город
void setWeather(int tempC, int code, const String& city);

// Заметки с сервера (новые сверху)
void setNotes(const std::vector<String>& list);

// Таймер, поставленный голосом или сервером: секунды
void startTimer(uint32_t seconds);

// Навигация
void key(Key k);
void scrollBy(int dy);
void nextScreen();
void prevScreen();
void goHome();

Touch loop();  // перерисовка, игры, таймера и обработка касаний; вызывать часто

uint32_t parseColor(const char* hex, uint32_t fallback);

}  // namespace ui