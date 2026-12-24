// Host test for the satellite passes (sat.c) and the orbit model (orbit.c),
// with CelesTrak's elements for the amateur satellites as saved on 23
// December 2026. The positions and passes expected are from the sgp4 and
// ephem libraries. Writes the picture if given a path.
#include <math.h>
#include <stdlib.h>

#include "common.h"
#include "orbit.h"
#include "sat.h"

static char answer[40000];
static size_t answer_len;
static sat_passes_t passes;
static char err[96];

static bool make(const char *wanted, double lat, double lon, time_t now, size_t piece) {
  sat_begin(&passes, wanted, lat, lon, now);
  for (size_t i = 0; i < answer_len; i += piece) sat_feed(answer + i, answer_len - i < piece ? answer_len - i : piece);
  return sat_end(err, sizeof(err));
}

int main(int argc, char **argv) {
  FILE *f = fopen("sat.tle", "rb");
  if (!f) {
    printf("no sat.tle (run from test/)\n");
    return 1;
  }
  answer_len = fread(answer, 1, sizeof(answer), f);
  fclose(f);

  // The orbit model against the reference implementation (km, TEME).
  orbit_t iss;
  CHECK(orbit_from_tle(&iss, "1 25544U 98067A   26357.51045748  .00004187  00000+0  81399-4 0  9990",
                       "2 25544  51.6328  83.0428 0006747 159.0065 201.1202 15.49964450601105"));
  CHECK(iss.number == 25544 && fabs(iss.epoch - 1798028103.526) < 0.01);
  double r[3], height, direction;
  CHECK(orbit_position(&iss, iss.epoch, r));
  double radius = sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
  CHECK(radius > 6778 && radius < 6810); // some 420 km up
  CHECK(orbit_position(&iss, iss.epoch + 3 * 86400, r));
  // Not elements, an orbit far out (which needs the deep-space model), and one that has come down.
  orbit_t other;
  CHECK(!orbit_from_tle(&other, "ISS (ZARYA)", "1 25544U 98067A   26357.51045748  .00004187  00000+0  81399-4 0  9990"));
  CHECK(!orbit_from_tle(&other, "1 14129U 83058B   26356.22346688  .00000062  00000+0  00000+0 0  9998",
                        "2 14129  26.0274 189.1798 5962163 166.8487 220.7747  2.05870592299361"));
  CHECK(!orbit_from_tle(&other, "1 25544U", "2 25544"));
  orbit_site_t site;
  orbit_site(&site, 47.6062, -122.3321);
  CHECK(orbit_look(&iss, &site, iss.epoch, &height, &direction) && height > -90 && height < 90 && direction >= 0 && direction < 360);

  // Passes over Seattle from 23 December 2026, 23:36:40 UTC.
  time_t now = 1798069000;
  const char *wanted = "25544, 27607, 43017, 44909, 7530";
  CHECK(make(wanted, 47.6062, -122.3321, now, 512));
  CHECK(passes.found == 5 && passes.count == SAT_PASSES && passes.made == (uint32_t)now);
  // AO-7 is up as the search begins; then, as ephem has them:
  CHECK(!strcmp(passes.pass[0].name, "AO-7") && passes.pass[0].rise == (uint32_t)now && labs((long)passes.pass[0].set - 1798069384) < 5);
  static const struct {
    const char *name;
    long rise, set;
    int height;
  } want[] = {{"SO-50", 1798073341, 1798073989, 10}, {"AO-7", 1798074856, 1798076170, 63}, {"RS-44", 1798077400, 1798078560, 28},
              {"SO-50", 1798079446, 1798080125, 12}, {"AO-7", 1798081672, 1798082937, 35}, {"RS-44", 1798084205, 1798085460, 70},
              {"SO-50", 1798085463, 1798086259, 34}, {"AO-91", 1798085727, 1798086393, 22}};
  for (int i = 0; i < 8; i++) {
    const sat_pass_t *p = &passes.pass[i + 1];
    bool ok = !strcmp(p->name, want[i].name) && labs((long)p->rise - want[i].rise) <= 5 && labs((long)p->set - want[i].set) <= 5 &&
              abs(p->height - want[i].height) <= 1 && p->peak > p->rise && p->peak < p->set;
    if (!ok) {
      printf("FAIL: pass %d: %s %u to %u, %d degrees\n", i + 1, p->name, (unsigned)p->rise, (unsigned)p->set, p->height);
      failures++;
    }
  }
  for (int i = 1; i < passes.count; i++) CHECK(passes.pass[i].rise >= passes.pass[i - 1].rise && passes.pass[i].height >= SAT_LOWEST);
  // The same in pieces of another size.
  sat_passes_t first = passes;
  CHECK(make(wanted, 47.6062, -122.3321, now, 7) && !memcmp(&first, &passes, sizeof(passes)));

  // How long the list is good for.
  CHECK(sat_fresh(&passes, wanted, 47.6062, -122.3321, now + 3600));
  CHECK(sat_fresh(&passes, "7530 44909 43017 27607 25544 ", 47.6062, -122.3321, now + 3600) == false); // another order: another list
  CHECK(!sat_fresh(&passes, "25544", 47.6062, -122.3321, now + 3600));
  CHECK(!sat_fresh(&passes, wanted, 47.7, -122.3321, now + 3600));
  CHECK(!sat_fresh(&passes, wanted, 47.6062, -122.3321, now + 13 * 3600));
  CHECK(!sat_fresh(&passes, wanted, 47.6062, -122.3321, now - 60));
  CHECK(!sat_fresh(&passes, wanted, 47.6062, -122.3321, (time_t)passes.pass[9].rise)); // nearly used up
  sat_passes_t never = {0};
  CHECK(!sat_fresh(&never, wanted, 47.6062, -122.3321, now));

  sat_draw(&passes, now, -8 * 3600, "", "Seattle, Washington", frame);
  if (argc > 1) save(argv[1]);
  CHECK(black(0, 0, EPD_WIDTH, 44) > 25000);
  for (int i = 0; i < 11; i++) CHECK(black(14, 84 + i * 34, 480, 24) > 300); // eleven rows fit
  CHECK(black(540, 60, 230, 230) > 1500);                                    // the sky chart
  // Later on the passes gone by are left out (five are left: one under way, four to come); after the last, the
  // screen says so.
  sat_draw(&passes, (time_t)passes.pass[8].rise + 1, -8 * 3600, "", "Seattle, Washington", frame);
  CHECK(black(14, 84, 480, 24) > 300 && black(14, 84 + 5 * 34, 480, 226) == 0);
  sat_draw(&passes, now + 86400, 0, "UTC", "Seattle, Washington", frame);
  CHECK(black(0, 60, EPD_WIDTH, 120) == 0 && black(0, 190, EPD_WIDTH, 40) > 500);

  // One satellite, a day ahead: the space station's five passes.
  CHECK(make("25544", 47.6062, -122.3321, now, 512) && passes.count == 5 && !strcmp(passes.pass[0].name, "ISS"));
  // The south, a place on the equator and the pole: nothing falls over.
  CHECK(make("25544 44909", -33.87, 151.21, now, 512) && passes.count == 9);
  CHECK(make(wanted, 0, 0, now, 512) && passes.count > 0);
  CHECK(make("44909", 90, 0, now, 512) && passes.count > 0); // RS-44 goes nearly over the poles
  sat_draw(&passes, now, 0, "UTC", "North Pole", frame);
  CHECK(make("25544", 90, 0, now, 512) && passes.count == 0); // the station never gets that far north
  CHECK(sat_fresh(&passes, "25544", 90, 0, now + 3600));
  sat_draw(&passes, now, 0, "UTC", "North Pole", frame);

  // Satellites that are not in the answer, and answers that are no elements.
  CHECK(!make("99999", 47.6062, -122.3321, now, 512) && strstr(err, "none of the satellites"));
  CHECK(!make("", 47.6062, -122.3321, now, 512) && strstr(err, "no satellites in the settings"));
  CHECK(make("99999, 25544", 47.6062, -122.3321, now, 512) && passes.found == 1);
  answer_len = (size_t)snprintf(answer, sizeof(answer), "<html>\n1 nothing\n2 here\n</html>\n");
  CHECK(!make(wanted, 47.6062, -122.3321, now, 512));

  if (failures) return 1;
  printf("test_sat: all tests passed\n");
  return 0;
}
