#ifndef COMPAT_H
#define COMPAT_H

#ifndef __dead
#if defined(__GNUC__) || defined(__clang__)
#define __dead		__attribute__((__noreturn__))
#else
#define __dead
#endif
#endif

#ifndef __OpenBSD__
#define pledge(promises, execpromises)	(0)
#endif

#ifndef HAVE_STRTONUM
#include "strtonum.h"
#endif

#endif /* COMPAT_H */
