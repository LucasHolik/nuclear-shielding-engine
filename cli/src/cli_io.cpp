#include "cli_io.hpp"

#include <ostream>

namespace nse::cli
{

bool flush_or_report(std::ostream &out, std::ostream &err)
{
  out.flush();
  if(out)
    return true;
  err << "nse_cli: cannot write to standard output\n";
  return false;
}

} // namespace nse::cli
