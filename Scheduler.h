#ifndef scheduler_h
#define scheduler_h
#include <Arduino.h>
#include <WebServer.h>
#include <ArduinoJson.h>

// User-configurable blind/group scheduler for ESPSomfy-RTS.
// Schedules are stored as JSON in LittleFS (/schedules.json) and run against
// local time (POSIX TZ from the existing NTP settings, so DST is automatic).

#define SCHED_MAX        16
#define SCHED_NAME_LEN   21
#define SCHED_FILE       "/schedules.json"

#define SCHED_TARGET_SHADE 0
#define SCHED_TARGET_GROUP 1

struct SomfySchedule {
  uint8_t id = 0;              // 0 = empty slot
  bool    enabled = true;
  char    name[SCHED_NAME_LEN] = "";
  uint8_t targetType = SCHED_TARGET_SHADE;
  uint8_t targetId = 0;
  int16_t upMinute = -1;       // minutes after local midnight, -1 = no UP action
  int16_t downMinute = -1;     // minutes after local midnight, -1 = no DOWN action
  uint8_t days = 0x7F;         // bit0=Sunday ... bit6=Saturday (same as tm_wday)
};

class SomfyScheduler {
  public:
    bool begin();
    void loop();
    // Create (id missing/0) or update (id present). Returns 0 on success, otherwise an error code.
    int8_t saveFromJSON(JsonObject &obj, uint8_t *outId);
    bool   remove(uint8_t id);
    void   toJSON(JsonDocument &doc);
    // Route handlers
    void handleList(WebServer &server);
    void handleSave(WebServer &server);
    void handleDelete(WebServer &server);
  private:
    SomfySchedule items[SCHED_MAX];
    // Runtime only: last date/action each schedule fired on, so it fires once per day.
    int32_t lastUp[SCHED_MAX];
    int32_t lastDown[SCHED_MAX];
    uint32_t lastCheck = 0;
    bool tzApplied = false;
    SomfySchedule *find(uint8_t id);
    bool load();
    bool persist();
    bool localNow(struct tm &t);
    void fire(SomfySchedule &s, bool up);
};
#endif
