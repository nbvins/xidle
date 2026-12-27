/*
 * strtonum() compatibility implementation.
 */

#include <errno.h>
#include <limits.h>
#include <stdlib.h>

#ifndef HAVE_STRTONUM

long long
strtonum(const char *nptr, long long minval, long long maxval,
    const char **errstr)
{
	long long val = 0;
	char *ep;
	const char *msg = NULL;
	int error = 0;
	int saved_errno;

	saved_errno = errno;

	if (nptr == NULL || minval > maxval) {
		msg = "invalid";
		error = EINVAL;
	} else {
		errno = 0;
		val = strtoll(nptr, &ep, 10);

		if (nptr == ep || *ep != '\0') {
			msg = "invalid";
			error = EINVAL;
		} else if (errno == ERANGE && val == LLONG_MIN) {
			msg = "too small";
			error = ERANGE;
		} else if (errno == ERANGE && val == LLONG_MAX) {
			msg = "too large";
			error = ERANGE;
		} else if (val < minval) {
			msg = "too small";
			error = ERANGE;
		} else if (val > maxval) {
			msg = "too large";
			error = ERANGE;
		}
	}

	if (errstr != NULL)
		*errstr = msg;

	errno = error ? error : saved_errno;

	return (error ? 0 : val);
}

#endif /* !HAVE_STRTONUM */
