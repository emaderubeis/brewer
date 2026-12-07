/* coords.h — Sky systems: ICRS, FK5 J2000, FK4 B1950, Galactic. */
#pragma once

void icrs_to_sys(int cs, double ra, double dec, double *a, double *b);

void sys_to_icrs(int cs, double a, double b, double *ra, double *dec);
