#include <LittleFS.h>
#include <time.h>
#include "ConfigSettings.h"
#include "Somfy.h"
#include "Scheduler.h"

extern ConfigSettings settings;
extern SomfyShadeController somfy;

static const char _sj[] = "application/json";

bool SomfyScheduler::begin() {
  for(uint8_t i = 0; i < SCHED_MAX; i++) { lastUp[i] = -1; lastDown[i] = -1; }
  return this->load();
}

SomfySchedule *SomfyScheduler::find(uint8_t id) {
  if(id == 0) return nullptr;
  for(uint8_t i = 0; i < SCHED_MAX; i++) if(items[i].id == id) return &items[i];
  return nullptr;
}

// ---------------------------------------------------------------- persistence
bool SomfyScheduler::load() {
  if(!LittleFS.exists(SCHED_FILE)) return true; // nothing saved yet
  File f = LittleFS.open(SCHED_FILE, "r");
  if(!f) return false;
  DynamicJsonDocument doc(6144);
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if(err) { Serial.printf("Scheduler: failed to parse %s: %s\n", SCHED_FILE, err.c_str()); return false; }
  uint8_t n = 0;
  for(JsonObject o : doc["schedules"].as<JsonArray>()) {
    if(n >= SCHED_MAX) break;
    SomfySchedule &s = items[n];
    s.id = o["id"] | 0;
    if(s.id == 0) continue;
    s.enabled = o["enabled"] | true;
    strlcpy(s.name, o["name"] | "", sizeof(s.name));
    s.targetType = o["targetType"] | 0;
    s.targetId = o["targetId"] | 0;
    s.upMinute = o["upMinute"] | -1;
    s.downMinute = o["downMinute"] | -1;
    s.days = o["days"] | 0x7F;
    n++;
  }
  Serial.printf("Scheduler: loaded %d schedule(s)\n", n);
  return true;
}

void SomfyScheduler::toJSON(JsonDocument &doc) {
  JsonArray arr = doc.createNestedArray("schedules");
  for(uint8_t i = 0; i < SCHED_MAX; i++) {
    SomfySchedule &s = items[i];
    if(s.id == 0) continue;
    JsonObject o = arr.createNestedObject();
    o["id"] = s.id;
    o["enabled"] = s.enabled;
    o["name"] = s.name;
    o["targetType"] = s.targetType;
    o["targetId"] = s.targetId;
    o["upMinute"] = s.upMinute;
    o["downMinute"] = s.downMinute;
    o["days"] = s.days;
  }
}

bool SomfyScheduler::persist() {
  DynamicJsonDocument doc(6144);
  this->toJSON(doc);
  // Write to a temp file first so a power cut can't leave a half-written schedule file.
  File f = LittleFS.open("/schedules.tmp", "w");
  if(!f) return false;
  size_t w = serializeJson(doc, f);
  f.close();
  if(w == 0) { LittleFS.remove("/schedules.tmp"); return false; }
  LittleFS.remove(SCHED_FILE);
  return LittleFS.rename("/schedules.tmp", SCHED_FILE);
}

// ---------------------------------------------------------------- editing
// Error codes: 1 = no free slot, 2 = unknown id, 3 = bad target, 4 = bad time, 5 = no action, 6 = no days
int8_t SomfyScheduler::saveFromJSON(JsonObject &obj, uint8_t *outId) {
  uint8_t id = obj["id"] | 0;
  SomfySchedule tmp;
  SomfySchedule *dst = nullptr;
  if(id != 0) {
    dst = this->find(id);
    if(!dst) return 2;
    tmp = *dst;
  }
  if(obj.containsKey("enabled")) tmp.enabled = obj["enabled"].as<bool>();
  if(obj.containsKey("name")) strlcpy(tmp.name, obj["name"] | "", sizeof(tmp.name));
  if(obj.containsKey("targetType")) tmp.targetType = obj["targetType"].as<uint8_t>();
  if(obj.containsKey("targetId")) tmp.targetId = obj["targetId"].as<uint8_t>();
  if(obj.containsKey("upMinute")) tmp.upMinute = obj["upMinute"].as<int16_t>();
  if(obj.containsKey("downMinute")) tmp.downMinute = obj["downMinute"].as<int16_t>();
  if(obj.containsKey("days")) tmp.days = obj["days"].as<uint8_t>() & 0x7F;

  if(tmp.targetType == SCHED_TARGET_SHADE) { if(!somfy.getShadeById(tmp.targetId)) return 3; }
  else if(tmp.targetType == SCHED_TARGET_GROUP) { if(!somfy.getGroupById(tmp.targetId)) return 3; }
  else return 3;
  if(tmp.upMinute < -1 || tmp.upMinute > 1439 || tmp.downMinute < -1 || tmp.downMinute > 1439) return 4;
  if(tmp.upMinute < 0 && tmp.downMinute < 0) return 5;
  if(tmp.days == 0) return 6;

  if(!dst) {
    // Find a free slot and the lowest unused id.
    for(uint8_t i = 0; i < SCHED_MAX && !dst; i++) if(items[i].id == 0) dst = &items[i];
    if(!dst) return 1;
    for(uint8_t cand = 1; cand <= 255; cand++) { if(!this->find(cand)) { tmp.id = cand; break; } }
  }
  uint8_t slot = dst - items;
  *dst = tmp;
  lastUp[slot] = -1; lastDown[slot] = -1;   // an edited schedule may fire again today
  if(outId) *outId = tmp.id;
  this->persist();
  return 0;
}

bool SomfyScheduler::remove(uint8_t id) {
  SomfySchedule *s = this->find(id);
  if(!s) return false;
  *s = SomfySchedule();
  this->persist();
  return true;
}

// ---------------------------------------------------------------- running
bool SomfyScheduler::localNow(struct tm &t) {
  time_t now;
  time(&now);
  // Before NTP sync the clock reads ~1970; don't act on that.
  if(now < 1700000000) return false;
  // The existing NTP code only applies the timezone if the first NTP sync
  // succeeded during boot. Make sure it is applied so local time (and DST) is right.
  if(!tzApplied && strlen(settings.NTP.posixZone) > 0) {
    setenv("TZ", settings.NTP.posixZone, 1);
    tzset();
    tzApplied = true;
  }
  localtime_r(&now, &t);
  return true;
}

void SomfyScheduler::fire(SomfySchedule &s, bool up) {
  somfy_commands cmd = up ? somfy_commands::Up : somfy_commands::Down;
  Serial.printf("Scheduler: '%s' -> %s %s %d\n", s.name, up ? "UP" : "DOWN",
                s.targetType == SCHED_TARGET_GROUP ? "group" : "shade", s.targetId);
  // Same calls the /shadeCommand and /groupCommand web handlers use.
  if(s.targetType == SCHED_TARGET_GROUP) {
    SomfyGroup *g = somfy.getGroupById(s.targetId);
    if(g) g->sendCommand(cmd, g->repeats);
  }
  else {
    SomfyShade *sh = somfy.getShadeById(s.targetId);
    if(sh) sh->sendCommand(cmd, sh->repeats);
  }
}

void SomfyScheduler::loop() {
  if(millis() - lastCheck < 1000) return;
  lastCheck = millis();
  struct tm t;
  if(!this->localNow(t)) return;
  int32_t dayKey = (t.tm_year + 1900) * 1000 + t.tm_yday;
  int16_t nowMin = t.tm_hour * 60 + t.tm_min;
  for(uint8_t i = 0; i < SCHED_MAX; i++) {
    SomfySchedule &s = items[i];
    if(s.id == 0 || !s.enabled) continue;
    if((s.days & (1 << t.tm_wday)) == 0) continue;
    // Fire during the scheduled minute, with one minute of grace in case the loop was busy.
    if(s.upMinute >= 0 && lastUp[i] != dayKey && nowMin >= s.upMinute && nowMin - s.upMinute <= 1) {
      lastUp[i] = dayKey;
      this->fire(s, true);
    }
    if(s.downMinute >= 0 && lastDown[i] != dayKey && nowMin >= s.downMinute && nowMin - s.downMinute <= 1) {
      lastDown[i] = dayKey;
      this->fire(s, false);
    }
  }
}

// ---------------------------------------------------------------- web handlers
static void sendErr(WebServer &server, int code, const char *desc) {
  String s = String("{\"status\":\"ERROR\",\"desc\":\"") + desc + "\"}";
  server.send(code, _sj, s);
}

void SomfyScheduler::handleList(WebServer &server) {
  DynamicJsonDocument doc(6144);
  this->toJSON(doc);
  struct tm t;
  JsonObject tmo = doc.createNestedObject("time");
  bool ok = this->localNow(t);
  tmo["valid"] = ok;
  if(ok) {
    char buf[40];
    strftime(buf, sizeof(buf), "%a %d %b %Y %H:%M:%S", &t);
    tmo["local"] = buf;
    strftime(buf, sizeof(buf), "%Z", &t);
    tmo["zone"] = buf;
  }
  String out;
  serializeJson(doc, out);
  server.send(200, _sj, out);
}

void SomfyScheduler::handleSave(WebServer &server) {
  if(server.method() == HTTP_OPTIONS) { server.send(200, "OK"); return; }
  if(!server.hasArg("plain")) { sendErr(server, 500, "No schedule object supplied."); return; }
  DynamicJsonDocument doc(512);
  if(deserializeJson(doc, server.arg("plain"))) { sendErr(server, 500, "Invalid JSON payload"); return; }
  JsonObject obj = doc.as<JsonObject>();
  uint8_t id = 0;
  int8_t err = this->saveFromJSON(obj, &id);
  if(err != 0) {
    const char *msg = "Could not save schedule.";
    switch(err) {
      case 1: msg = "No free schedule slots (max 16)."; break;
      case 2: msg = "Schedule not found."; break;
      case 3: msg = "Target blind or group does not exist."; break;
      case 4: msg = "Invalid time."; break;
      case 5: msg = "Set at least one of UP or DOWN time."; break;
      case 6: msg = "Select at least one day."; break;
    }
    sendErr(server, 500, msg);
    return;
  }
  this->handleList(server);
}

void SomfyScheduler::handleDelete(WebServer &server) {
  if(server.method() == HTTP_OPTIONS) { server.send(200, "OK"); return; }
  uint8_t id = 0;
  if(server.hasArg("plain")) {
    DynamicJsonDocument doc(128);
    if(!deserializeJson(doc, server.arg("plain"))) id = doc["id"] | 0;
  }
  else if(server.hasArg("id")) id = atoi(server.arg("id").c_str());
  if(!this->remove(id)) { sendErr(server, 500, "Schedule not found."); return; }
  this->handleList(server);
}
