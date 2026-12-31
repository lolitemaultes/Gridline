// Gridline - K-487 phase 2: how English words are said, one by one (see SpeechEnglish.cpp).
#pragma once
#include <string>
#include <vector>

namespace gl::speech::front {

// The sounds of a lower-case word ("AH B AW1 T"), or nullptr when it is not on the list.
const char* englishWord(const std::string& word);
std::vector<std::string> englishWords();  // the whole list

}  // namespace gl::speech::front
