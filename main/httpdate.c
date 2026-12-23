#include "httpdate.h"

#include <stdio.h>
#include <string.h>

time_t utc_epoch(int year, int month, int day, int hour, int minute, int second) {
  if (month < 1 || month > 12 || year < 1970) return 0;
  // Days from civil (Howard Hinnant): years start in March.
  int y = year - (month <= 2);
  int era = y / 400, yoe = y - era * 400;
  int doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  long long days = (long long)era * 146097 + doe - 719468;
  return (time_t)(days * 86400 + hour * 3600 + minute * 60 + second);
}

time_t http_date(const char *date) {
  static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  int day, year, hour, minute, second;
  char month[4];
  if (sscanf(date, "%*3s, %d %3s %d %d:%d:%d", &day, month, &year, &hour, &minute, &second) != 6) return 0;
  const char *found = strstr(months, month);
  if (!found || (found - months) % 3) return 0;
  return utc_epoch(year, (int)(found - months) / 3 + 1, day, hour, minute, second);
}

time_t iso_date(const char *text) {
  int year, month, day, hour, minute, second;
  if (sscanf(text, "%d-%d-%dT%d:%d:%d", &year, &month, &day, &hour, &minute, &second) != 6) return 0;
  return utc_epoch(year, month, day, hour, minute, second);
}
