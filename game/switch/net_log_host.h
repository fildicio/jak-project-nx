#pragma once
/*!
 * FIX 198 (AI-assisted): the live log over wifi is only for development. The address comes from
 * sdmc:/gk_log_host.txt ("192.168.0.30:9000", port optional); there is no built-in address any more.
 */
#include <cstdlib>
#include <string>

/*!
 * Returns false if the text holds no address.
 */
inline bool switch_parse_log_host(std::string text, std::string* host, int* port) {
  text.erase(text.find_last_not_of(" \r\n\t") + 1);
  text.erase(0, text.find_first_not_of(" \r\n\t"));
  *port = 9000;
  const auto colon = text.find(':');
  if (colon != std::string::npos) {
    const int p = atoi(text.c_str() + colon + 1);
    if (p > 0 && p < 65536) {
      *port = p;
    }
    text.resize(colon);
  }
  *host = text;
  return !text.empty();
}
