#include "orbit.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "httpdate.h"

#define TWO_PI (2 * M_PI)
#define RADIANS (M_PI / 180)

// The earth as the elements are made for it (WGS 72).
#define EARTH_KM 6378.135
#define XKE      0.0743669161331734132 // sqrt(GM) in earth radii^1.5 per minute
#define J2       0.001082616
#define J3       -0.00000253881
#define J4       -0.00000165597
#define J3OJ2    (J3 / J2)
#define X2O3     (2.0 / 3.0)

// A number in fixed columns of a line (first column 1), as TLEs have them.
static double field(const char *line, int from, int to) {
  char text[20];
  int n = to - from + 1;
  memcpy(text, line + from - 1, (size_t)n);
  text[n] = '\0';
  return atof(text);
}

// " 68708-4" is 0.68708e-4: the decimal point is left out.
static double implied(const char *line, int from, int to) {
  char text[24];
  int n = 0;
  bool point = false;
  for (int i = from - 1; i < to; i++) {
    char c = line[i];
    if (c == ' ') continue;
    if ((c == '-' || c == '+') && !point) {
      text[n++] = c;
    } else if (c == '-' || c == '+') {
      text[n++] = 'e';
      text[n++] = c;
    } else {
      if (!point) {
        text[n++] = '.';
        point = true;
      }
      text[n++] = c;
    }
  }
  text[n] = '\0';
  return atof(text);
}

bool orbit_from_tle(orbit_t *o, const char *line1, const char *line2) {
  if (strlen(line1) < 68 || strlen(line2) < 68 || line1[0] != '1' || line2[0] != '2' || line1[1] != ' ' || line2[1] != ' ') {
    return false;
  }
  memset(o, 0, sizeof(*o));
  o->number = (int)field(line1, 3, 7);
  int year = (int)field(line1, 19, 20);
  year += year < 57 ? 2000 : 1900;
  double day = field(line1, 21, 32);
  o->epoch = (double)utc_epoch(year, 1, 1, 0, 0, 0) + (day - 1) * 86400;
  o->bstar = implied(line1, 54, 61);
  o->inclo = field(line2, 9, 16) * RADIANS;
  o->nodeo = field(line2, 18, 25) * RADIANS;
  o->ecco = field(line2, 27, 33) * 1e-7;
  o->argpo = field(line2, 35, 42) * RADIANS;
  o->mo = field(line2, 44, 51) * RADIANS;
  double revs_per_day = field(line2, 53, 63);
  if (revs_per_day < 6.4 || revs_per_day > 18 || o->ecco < 0 || o->ecco >= 1) return false; // 6.4: 225 minutes
  double no_kozai = revs_per_day * TWO_PI / 1440;

  // The mean motion as SGP4 means it.
  double eccsq = o->ecco * o->ecco, omeosq = 1 - eccsq, rteosq = sqrt(omeosq);
  double cosio = cos(o->inclo), cosio2 = cosio * cosio, sinio = sin(o->inclo);
  double ak = pow(XKE / no_kozai, X2O3);
  double d1 = 0.75 * J2 * (3 * cosio2 - 1) / (rteosq * omeosq);
  double del = d1 / (ak * ak);
  double adel = ak * (1 - del * del - del * (1.0 / 3 + 134 * del * del / 81));
  del = d1 / (adel * adel);
  o->no = no_kozai / (1 + del);
  double ao = pow(XKE / o->no, X2O3);
  double po = ao * omeosq, con42 = 1 - 5 * cosio2;
  o->con41 = -con42 - cosio2 - cosio2;
  double posq = po * po, rp = ao * (1 - o->ecco);
  if (rp < 1) return false; // below the ground

  o->simple = rp < 220 / EARTH_KM + 1;
  double sfour = 78 / EARTH_KM + 1, qzms24 = pow((120.0 - 78) / EARTH_KM, 4);
  double perige = (rp - 1) * EARTH_KM;
  if (perige < 156) {
    sfour = perige < 98 ? 20 : perige - 78;
    qzms24 = pow((120 - sfour) / EARTH_KM, 4);
    sfour = sfour / EARTH_KM + 1;
  }
  double pinvsq = 1 / posq;
  double tsi = 1 / (ao - sfour);
  o->eta = ao * o->ecco * tsi;
  double etasq = o->eta * o->eta, eeta = o->ecco * o->eta;
  double psisq = fabs(1 - etasq);
  double coef = qzms24 * pow(tsi, 4);
  double coef1 = coef / pow(psisq, 3.5);
  double cc2 = coef1 * o->no *
               (ao * (1 + 1.5 * etasq + eeta * (4 + etasq)) +
                0.375 * J2 * tsi / psisq * o->con41 * (8 + 3 * etasq * (8 + etasq)));
  o->cc1 = o->bstar * cc2;
  double cc3 = o->ecco > 1e-4 ? -2 * coef * tsi * J3OJ2 * o->no * sinio / o->ecco : 0;
  o->x1mth2 = 1 - cosio2;
  o->cc4 = 2 * o->no * coef1 * ao * omeosq *
           (o->eta * (2 + 0.5 * etasq) + o->ecco * (0.5 + 2 * etasq) -
            J2 * tsi / (ao * psisq) *
                (-3 * o->con41 * (1 - 2 * eeta + etasq * (1.5 - 0.5 * eeta)) +
                 0.75 * o->x1mth2 * (2 * etasq - eeta * (1 + etasq)) * cos(2 * o->argpo)));
  o->cc5 = 2 * coef1 * ao * omeosq * (1 + 2.75 * (etasq + eeta) + eeta * etasq);
  double cosio4 = cosio2 * cosio2;
  double temp1 = 1.5 * J2 * pinvsq * o->no;
  double temp2 = 0.5 * temp1 * J2 * pinvsq;
  double temp3 = -0.46875 * J4 * pinvsq * pinvsq * o->no;
  o->mdot = o->no + 0.5 * temp1 * rteosq * o->con41 + 0.0625 * temp2 * rteosq * (13 - 78 * cosio2 + 137 * cosio4);
  o->argpdot = -0.5 * temp1 * con42 + 0.0625 * temp2 * (7 - 114 * cosio2 + 395 * cosio4) +
               temp3 * (3 - 36 * cosio2 + 49 * cosio4);
  double xhdot1 = -temp1 * cosio;
  o->nodedot = xhdot1 + (0.5 * temp2 * (4 - 19 * cosio2) + 2 * temp3 * (3 - 7 * cosio2)) * cosio;
  o->omgcof = o->bstar * cc3 * cos(o->argpo);
  o->xmcof = o->ecco > 1e-4 ? -X2O3 * coef * o->bstar / eeta : 0;
  o->nodecf = 3.5 * omeosq * xhdot1 * o->cc1;
  o->t2cof = 1.5 * o->cc1;
  o->xlcof = -0.25 * J3OJ2 * sinio * (3 + 5 * cosio) / (fabs(cosio + 1) > 1.5e-12 ? 1 + cosio : 1.5e-12);
  o->aycof = -0.5 * J3OJ2 * sinio;
  double delmotemp = 1 + o->eta * cos(o->mo);
  o->delmo = delmotemp * delmotemp * delmotemp;
  o->sinmao = sin(o->mo);
  o->x7thm1 = 7 * cosio2 - 1;
  if (!o->simple) {
    double cc1sq = o->cc1 * o->cc1;
    o->d2 = 4 * ao * tsi * cc1sq;
    double temp = o->d2 * tsi * o->cc1 / 3;
    o->d3 = (17 * ao + sfour) * temp;
    o->d4 = 0.5 * temp * ao * tsi * (221 * ao + 31 * sfour) * o->cc1;
    o->t3cof = o->d2 + 2 * cc1sq;
    o->t4cof = 0.25 * (3 * o->d3 + o->cc1 * (12 * o->d2 + 10 * cc1sq));
    o->t5cof = 0.2 * (3 * o->d4 + 12 * o->cc1 * o->d3 + 6 * o->d2 * o->d2 + 15 * cc1sq * (2 * o->d2 + cc1sq));
  }
  return true;
}

bool orbit_position(const orbit_t *o, double when, double position[3]) {
  double t = (when - o->epoch) / 60; // minutes

  // The slow changes: the pull of the earth's bulge, and drag.
  double xmdf = o->mo + o->mdot * t, argpdf = o->argpo + o->argpdot * t, nodedf = o->nodeo + o->nodedot * t;
  double argpm = argpdf, mm = xmdf, t2 = t * t;
  double nodem = nodedf + o->nodecf * t2;
  double tempa = 1 - o->cc1 * t, tempe = o->bstar * o->cc4 * t, templ = o->t2cof * t2;
  if (!o->simple) {
    double delomg = o->omgcof * t;
    double delmtemp = 1 + o->eta * cos(xmdf);
    double delm = o->xmcof * (delmtemp * delmtemp * delmtemp - o->delmo);
    double temp = delomg + delm;
    mm = xmdf + temp;
    argpm = argpdf - temp;
    double t3 = t2 * t, t4 = t3 * t;
    tempa = tempa - o->d2 * t2 - o->d3 * t3 - o->d4 * t4;
    tempe = tempe + o->bstar * o->cc5 * (sin(mm) - o->sinmao);
    templ = templ + o->t3cof * t3 + t4 * (o->t4cof + t * o->t5cof);
  }
  double em = o->ecco - tempe;
  double am = pow(XKE / o->no, X2O3) * tempa * tempa;
  if (em >= 1 || em < -0.001 || am < 0.95) return false;
  if (em < 1e-6) em = 1e-6;
  mm = mm + o->no * templ;
  double xlm = mm + argpm + nodem;
  nodem = fmod(nodem, TWO_PI);
  argpm = fmod(argpm, TWO_PI);
  xlm = fmod(xlm, TWO_PI);
  mm = fmod(xlm - argpm - nodem, TWO_PI);
  double sinip = sin(o->inclo), cosip = cos(o->inclo);

  // The fast ones, round each orbit.
  double axnl = em * cos(argpm);
  double temp = 1 / (am * (1 - em * em));
  double aynl = em * sin(argpm) + temp * o->aycof;
  double xl = mm + argpm + nodem + temp * o->xlcof * axnl;
  double u = fmod(xl - nodem, TWO_PI), eo1 = u, tem5 = 9999.9, sineo1 = 0, coseo1 = 1;
  for (int tries = 0; fabs(tem5) >= 1e-12 && tries < 10; tries++) { // Kepler's equation
    sineo1 = sin(eo1);
    coseo1 = cos(eo1);
    tem5 = 1 - coseo1 * axnl - sineo1 * aynl;
    tem5 = (u - aynl * coseo1 + axnl * sineo1 - eo1) / tem5;
    if (fabs(tem5) >= 0.95) tem5 = tem5 > 0 ? 0.95 : -0.95;
    eo1 += tem5;
  }
  double ecose = axnl * coseo1 + aynl * sineo1, esine = axnl * sineo1 - aynl * coseo1;
  double el2 = axnl * axnl + aynl * aynl;
  double pl = am * (1 - el2);
  if (pl < 0) return false;
  double rl = am * (1 - ecose);
  double betal = sqrt(1 - el2);
  temp = esine / (1 + betal);
  double sinu = am / rl * (sineo1 - aynl - axnl * temp), cosu = am / rl * (coseo1 - axnl + aynl * temp);
  double su = atan2(sinu, cosu);
  double sin2u = (cosu + cosu) * sinu, cos2u = 1 - 2 * sinu * sinu;
  temp = 1 / pl;
  double temp1 = 0.5 * J2 * temp, temp2 = temp1 * temp;
  double mrt = rl * (1 - 1.5 * temp2 * betal * o->con41) + 0.5 * temp1 * o->x1mth2 * cos2u;
  su = su - 0.25 * temp2 * o->x7thm1 * sin2u;
  double xnode = nodem + 1.5 * temp2 * cosip * sin2u;
  double xinc = o->inclo + 1.5 * temp2 * cosip * sinip * cos2u;
  if (mrt < 1) return false; // it has come down

  double sinsu = sin(su), cossu = cos(su), snod = sin(xnode), cnod = cos(xnode), sini = sin(xinc), cosi = cos(xinc);
  double xmx = -snod * cosi, xmy = cnod * cosi;
  position[0] = mrt * (xmx * sinsu + cnod * cossu) * EARTH_KM;
  position[1] = mrt * (xmy * sinsu + snod * cossu) * EARTH_KM;
  position[2] = mrt * sini * sinsu * EARTH_KM;
  return true;
}

void orbit_site(orbit_site_t *site, double lat_degrees, double lon_degrees) {
  // On the earth as maps have it (WGS 84), at sea level.
  double lat = lat_degrees * RADIANS, lon = lon_degrees * RADIANS;
  double a = 6378.137, e2 = 0.00669437999014;
  double n = a / sqrt(1 - e2 * sin(lat) * sin(lat));
  site->lon = lon;
  site->x = n * cos(lat) * cos(lon);
  site->y = n * cos(lat) * sin(lon);
  site->z = n * (1 - e2) * sin(lat);
  site->south[0] = sin(lat) * cos(lon), site->south[1] = sin(lat) * sin(lon), site->south[2] = -cos(lat);
  site->east[0] = -sin(lon), site->east[1] = cos(lon), site->east[2] = 0;
  site->up[0] = cos(lat) * cos(lon), site->up[1] = cos(lat) * sin(lon), site->up[2] = sin(lat);
}

bool orbit_look(const orbit_t *orbit, const orbit_site_t *site, double when, double *elevation, double *azimuth) {
  double r[3];
  if (!orbit_position(orbit, when, r)) return false;
  // How far the earth has turned (sidereal time at Greenwich).
  double days = when / 86400 - 10957.5; // since noon on 1 January 2000
  double turn = fmod(280.46061837 + 360.98564736629 * days, 360) * RADIANS;
  double x = r[0] * cos(turn) + r[1] * sin(turn) - site->x;
  double y = -r[0] * sin(turn) + r[1] * cos(turn) - site->y;
  double z = r[2] - site->z;
  double south = x * site->south[0] + y * site->south[1] + z * site->south[2];
  double east = x * site->east[0] + y * site->east[1];
  double up = x * site->up[0] + y * site->up[1] + z * site->up[2];
  *elevation = atan2(up, sqrt(south * south + east * east)) / RADIANS;
  double az = atan2(east, -south) / RADIANS;
  *azimuth = az < 0 ? az + 360 : az;
  return true;
}
