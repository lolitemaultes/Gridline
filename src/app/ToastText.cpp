// Gridline — J-78: notification card text. See ToastText.h.
#include "ToastText.h"

namespace gl::toast {

double lifetime(bool error) { return error ? 9.0 : 3.5; }

std::string clipboardText(const std::string& english, const std::string& details, bool error) {
  std::string s = error ? "Error: " + english : english;
  if (!details.empty() && english.find(details) == std::string::npos) s += "\n" + details;
  return s;
}

void splitLead(const std::string& text, std::string& lead, std::string& rest) {
  size_t end = std::string::npos;  // just past the stop
  for (size_t i = 0; i + 1 < text.size(); ++i) {
    if ((text[i] == '.' || text[i] == '!' || text[i] == '?') && text[i + 1] == ' ') {
      end = i + 1;
      break;
    }
    if (text.compare(i, 3, "\xE3\x80\x82") == 0) {  // 。
      end = i + 3;
      break;
    }
  }
  size_t from = end;
  while (from != std::string::npos && from < text.size() && text[from] == ' ') ++from;
  if (end == std::string::npos || from >= text.size()) {
    const std::string whole = text;
    lead.clear();
    rest = whole;
    return;
  }
  const std::string whole = text;  // (text may be `rest` itself)
  lead = whole.substr(0, end);
  rest = whole.substr(from);
}

}  // namespace gl::toast
