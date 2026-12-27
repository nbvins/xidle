#ifndef STRTONUM_H
#define STRTONUM_H

#ifndef HAVE_STRTONUM
long long strtonum(const char *, long long, long long, const char **);
#endif

#endif /* STRTONUM_H */

