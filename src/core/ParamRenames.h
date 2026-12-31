// Gridline - K-583: plugin parameters that changed their name. Files keep a parameter by its number, so only a name
// someone types or an assistant remembers needs this.
#pragma once
#include <string>
#include <vector>

namespace gl {

// The parameter of `type` called `want` among the present `names` (any case; spaces, "-" and "_" do not count): a present
// name first, else one that had this name before; -1 when none.
int paramNamed(const std::string& type, const std::vector<std::string>& names, const std::string& want);
// The present name of `type`'s parameter that was called `old`, or null.
const char* renamedParam(const std::string& type, const std::string& old);

}  // namespace gl
