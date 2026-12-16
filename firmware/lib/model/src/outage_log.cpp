#include "outage_log.h"

namespace model {

void OutageLog::load(const std::vector<LogEntry>& oldestFirst) {
  log_ = oldestFirst;
  if (static_cast<int>(log_.size()) > kMax) log_.erase(log_.begin(), log_.end() - kMax);
  for (auto& e : log_) {
    e.open = false;
    e.timeless = false;
  }
  for (auto& t : tr_) t = Tracker{};
  ++version_;
}

int OutageLog::add(EventType t, uint32_t start, bool open, uint32_t startMs, uint8_t detail) {
  if (static_cast<int>(log_.size()) >= kMax) {
    log_.erase(log_.begin());
    for (auto& tr : tr_)
      if (tr.index >= 0) --tr.index;  // shifted; -1 if it was the dropped one
  }
  LogEntry e;
  e.start = start;
  e.type = t;
  e.open = open;
  e.detail = detail;
  e.timeless = start == 0;
  e.addedMs = startMs;
  log_.push_back(e);
  return static_cast<int>(log_.size()) - 1;
}

void OutageLog::changed(uint32_t nowMs) {
  ++version_;
  if (!dirty_) {
    dirty_ = true;
    dirtySinceMs_ = nowMs;
  }
}

void OutageLog::track(EventType t, bool bad, uint32_t nowMs, uint32_t epochNow, uint32_t minS) {
  const int i = static_cast<int>(t);
  if (i <= 0 || i >= kEventTypes) return;
  Tracker& tr = tr_[i];
  if (bad != tr.raw) {
    tr.raw = bad;
    tr.edgeMs = nowMs;
    if (bad && !tr.bad) tr.badSinceMs = nowMs;
  }
  if (tr.raw == tr.bad || nowMs - tr.edgeMs < minS * 1000u) return;
  tr.bad = tr.raw;
  if (tr.bad) {
    const bool mergeable = tr.index >= 0 && !log_[tr.index].open && nowMs - tr.clearedMs < kMergeS * 1000u;
    if (mergeable) {  // came back within a minute: the same outage, not a new one
      log_[tr.index].open = true;
      log_[tr.index].dur = 0;
    } else {
      tr.eventStartMs = tr.badSinceMs;
      const uint32_t ago = (nowMs - tr.badSinceMs) / 1000;
      tr.index = add(t, epochNow ? epochNow - ago : 0, true, tr.badSinceMs, 0);
    }
  } else if (tr.index >= 0 && log_[tr.index].open) {
    LogEntry& e = log_[tr.index];
    e.dur = (tr.edgeMs - tr.eventStartMs) / 1000;  // lasted until the condition first cleared
    if (!e.start && epochNow) {
      e.start = epochNow - (nowMs - tr.eventStartMs) / 1000;
      e.timeless = false;
    }
    e.open = false;
    tr.clearedMs = tr.edgeMs;  // index kept: a quick return reopens this entry
  } else {
    return;
  }
  changed(nowMs);
}

void OutageLog::instant(EventType t, uint32_t nowMs, uint32_t epochNow, uint8_t detail) {
  add(t, epochNow, false, nowMs, detail);
  changed(nowMs);
}

void OutageLog::clear() {
  log_.clear();
  for (auto& tr : tr_) tr.index = -1;
  ++version_;
  dirty_ = true;
  dirtySinceMs_ = 0;
}

void OutageLog::timeKnown(uint32_t nowMs, uint32_t epochNow) {
  if (!epochNow) return;
  bool any = false;
  for (auto& e : log_)
    if (e.timeless && !e.start) {
      e.start = epochNow - (nowMs - e.addedMs) / 1000;
      e.timeless = false;
      any = true;
    }
  if (any) changed(nowMs);
}

bool OutageLog::saveDue(uint32_t nowMs) const {
  if (!dirty_) return false;
  if (nowMs - dirtySinceMs_ < kFirstSaveMs) return false;  // let a burst of changes settle
  return !everSaved_ || nowMs - lastSaveMs_ >= kSaveEveryMs;
}

void OutageLog::markSaved(uint32_t nowMs) {
  dirty_ = false;
  everSaved_ = true;
  lastSaveMs_ = nowMs;
}

const char* eventName(EventType t, uint8_t detail) {
  switch (t) {
    case EventType::LineDown: return "Internet line down";
    case EventType::NoInternet: return "Internet not answering";
    case EventType::DnsFail: return "DNS failing";
    case EventType::RouterSilent: return "Router not answering";
    case EventType::ScreenWifi: return "Screen lost Wi-Fi";
    case EventType::RouterRestart: return "Router restarted";
    case EventType::WanReconnect: return "Internet reconnected";
    case EventType::HeavyLoss: return "Heavy packet loss";
    case EventType::ApLeft: return "Screen left a Wi-Fi point that did not reach the router";
    case EventType::RouterUpdate: return "Router update started (approved on screen)";
    case EventType::TouchRecovered: return detail == 2 ? "Touch was stuck: chip restarted" : "Touch was stuck: bus restarted";
    case EventType::RebootFromScreen: return "Reboot sent from screen";
    case EventType::ScreenWeak: return "Screen Wi-Fi too weak";
    case EventType::ScreenRestart:
      switch (static_cast<RestartKind>(detail)) {
        case RestartKind::PowerOn: return "Screen started (power or RST)";
        case RestartKind::Crash: return "Screen restarted after a crash";
        case RestartKind::Watchdog: return "Screen restarted by its watchdog";
        case RestartKind::PowerDip: return "Screen restarted: power dip";
        default: return "Screen restarted";
      }
    case EventType::Count: break;
  }
  return "?";
}

}  // namespace model
