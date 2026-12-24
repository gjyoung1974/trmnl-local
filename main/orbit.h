// Where a satellite is: the SGP4 orbit model for satellites near the earth
// (orbits of less than 225 minutes; those farther out need more, which this
// leaves out), from the two-line elements that are published for them, and
// where one is in the sky of a place. After Vallado's "Revisiting Spacetrack
// Report #3". Plain C.
#pragma once

#include <stdbool.h>
#include <time.h>

// A satellite's orbit, ready to work with.
typedef struct {
  int number;   // its catalogue number
  double epoch; // when the elements were right, seconds since 1970
  // The elements: drag term, eccentricity, and in radians (per minute) the
  // perigee, inclination, mean anomaly, mean motion and ascending node.
  double bstar, ecco, argpo, inclo, mo, no, nodeo;
  // What SGP4 works out from them once.
  bool simple;
  double con41, cc1, cc4, cc5, d2, d3, d4, delmo, eta, argpdot, omgcof, sinmao, t2cof, t3cof, t4cof, t5cof;
  double x1mth2, x7thm1, mdot, nodedot, xlcof, xmcof, nodecf, aycof;
} orbit_t;

// From the two lines of a set of elements. False if they are not elements, or
// the orbit is not one near the earth.
bool orbit_from_tle(orbit_t *orbit, const char *line1, const char *line2);

// Where the satellite is at a time (seconds since 1970, with fractions): km
// from the centre of the earth, on axes that do not turn with it (TEME).
// False if the orbit has decayed.
bool orbit_position(const orbit_t *orbit, double when, double position[3]);

// A place on the ground, ready to look up from.
typedef struct {
  double lon;          // radians
  double x, y, z;      // km from the centre of the earth, turning with it
  double south[3], east[3], up[3];
} orbit_site_t;

void orbit_site(orbit_site_t *site, double lat_degrees, double lon_degrees);

// Where the satellite is in the sky of the site: degrees above the horizon
// (below: negative) and clockwise from north. False if the orbit has decayed.
bool orbit_look(const orbit_t *orbit, const orbit_site_t *site, double when, double *elevation, double *azimuth);
