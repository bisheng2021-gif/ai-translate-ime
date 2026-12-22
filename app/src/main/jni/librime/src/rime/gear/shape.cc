//
// Copyright RIME Developers
// Distributed under the BSD License
//
// 2013-07-02 GONG Chen <chen.sst@gmail.com>
//
#include <sstream>
#include <algorithm>
#include <rime/context.h>
#include <rime/engine.h>
#include <rime/key_event.h>
#include <rime/gear/shape.h>

namespace rime {

// CyIME: full width covers punctuation only. The punctuator still picks its
// full_shape table, but committed words, raw letters, digits and spaces stay ASCII
// (GitHub is never committed as ＧｉｔＨｕｂ). Japanese turns cyime_full_shape_ascii
// on for its full-width 英数.
static bool WidensAscii(Context* ctx) {
  return ctx->get_option("full_shape") &&
         ctx->get_option("cyime_full_shape_ascii");
}

void ShapeFormatter::Format(string* text) {
  if (!WidensAscii(engine_->context())) {
    return;
  }
  if (std::all_of(text->cbegin(), text->cend(),
                  [](auto ch) { return (ch < 0x20 || ch > 0x7e); })) {
    return;
  }
  std::ostringstream oss;
  for (char ch : *text) {
    if (ch == 0x20) {
      oss << "\xe3\x80\x80";
    } else if (ch > 0x20 && ch <= 0x7e) {
      ch -= 0x20;
      oss << '\xef' << char('\xbc' + ch / 0x40) << char('\x80' + ch % 0x40);
    } else {
      oss << ch;
    }
  }
  *text = oss.str();
}

ProcessResult ShapeProcessor::ProcessKeyEvent(const KeyEvent& key_event) {
  DLOG(INFO) << "shape_processor: " << key_event;
  if (!WidensAscii(engine_->context())) {
    return kNoop;
  }
  if (key_event.ctrl() || key_event.alt() || key_event.super() ||
      key_event.release()) {
    return kNoop;
  }
  int ch = key_event.keycode();
  if (ch < 0x20 || ch > 0x7e) {
    return kNoop;
  }
  string wide(1, ch);
  formatter_.Format(&wide);
  engine_->sink()(wide);
  return kAccepted;
}

}  // namespace rime
