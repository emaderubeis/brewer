/* coords.h — Sky systems: ICRS, FK5 J2000, FK4 B1950, Galactic. */
#pragma once

void icrs_to_sys(int cs, double ra, double dec, double *a, double *b);

void sys_to_icrs(int cs, double a, double b, double *ra, double *dec);

/* FK4 B1950 ↔ ICRS; eterms: positions include the E-terms of aberration (false for FK4-NO-E) */
void fk4_to_icrs(double a, double b, bool eterms, double *ra, double *dec);
void icrs_to_fk4(double ra, double dec, bool eterms, double *a, double *b);

/* FK4 at any equinox and epoch of observation (Julian year): matrix and E-terms, then apply */
void fk4_setup(double equinox, double epoch, double m[3][3], double et[3]);
void fk4_apply(const double m[3][3], const double et[3], bool eterms, double a, double b, double *ra, double *dec);
void fk4_unapply(const double m[3][3], const double et[3], bool eterms, double ra, double dec, double *a, double *b);
double bepoch_to_jyear(double b);
void icrs_bias_matrix(double rb[3][3]);
void rot_axis_matrix(int ax, double phi, double m[3][3]);
void prec_matrix(double zeta, double theta, double z, double m[3][3]);
