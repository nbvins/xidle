/*	$OpenBSD: xidle.c,v 1.11 2026/09/13 09:19:28 matthieu Exp $	*/
/*
 * Copyright (c) 2005 Federico G. Schwindt
 * Copyright (c) 2005 Claudio Castiglia
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE OPENBSD PROJECT AND CONTRIBUTORS
 * ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE OPENBSD
 * PROJECT OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include <X11/Xlib.h>
#include <X11/Xresource.h>
#include <X11/extensions/scrnsaver.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include <err.h>
#include <fcntl.h>
#include <limits.h>
#include <paths.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "compat.h"	/* compatibility definitions */

#ifndef CLASS_NAME
#define CLASS_NAME	"XIdle"
#endif

#ifndef PATH_PROG
#define PATH_PROG	"/usr/local/bin/xlock"
#endif


enum {
	north = 0x01,
	south = 0x02,
	east  = 0x04,
	west  = 0x08,
	none  = 0x10,
};

enum { XIDLE_LOCK = 1, XIDLE_DIE = 2 };

struct xinfo {
	Display		*dpy;
	Window		 win;
	int		 coord_x;
	int		 coord_y;

	int		 saver_event;	/* Only if Xss ext is available */

	int		 saved_timeout;
	int		 saved_interval;
	int		 saved_pref_blank;
	int		 saved_allow_exp;
	int		 saver_changed;
};

static struct xinfo x;

static int sigfd[2];
static volatile sig_atomic_t sigflags;

static XrmOptionDescRec fopts[] = {
	{ "-area",	".area",	XrmoptionSepArg,	(caddr_t)NULL },
	{ "-delay",	".delay",	XrmoptionSepArg,	(caddr_t)NULL },
	{ "-display",	".display",	XrmoptionSepArg,	(caddr_t)NULL },
	{ "-program",	".program",	XrmoptionSepArg,	(caddr_t)NULL },
	{ "-timeout",	".timeout",	XrmoptionSepArg,	(caddr_t)NULL },

	{ "-no",	".position",	XrmoptionNoArg,		(caddr_t)"no" },
	{ "-ne",	".position",	XrmoptionNoArg,		(caddr_t)"ne" },
	{ "-nw",	".position", 	XrmoptionNoArg,		(caddr_t)"nw" },
	{ "-se",	".position",	XrmoptionNoArg,		(caddr_t)"se" },
	{ "-sw",	".position",	XrmoptionNoArg,		(caddr_t)"sw" }
};

extern char *__progname;

static void	action(struct xinfo *, char **);
static void	close_x(struct xinfo *);
static void	check_signals(struct xinfo *, char **);
static void	wait_delay(int, struct xinfo *, char **);
static Bool	getres(XrmValue *, const XrmDatabase, const char *,
		    const char *);
static void	init_x(struct xinfo *, int, int, int);
static void	handler(int);
static void	parse_opts(int, char **, Display **, int *, int *, int *,
		    int *, char **);
static int	str2pos(const char *);
static __dead void usage(void);


static __dead void
usage(void)
{
	fprintf(stderr, "Usage:\n%s %s\n", __progname,
	    "[-area pixels] [-delay secs] [-display host:dpy] "
	    "[-no | -ne | -nw | -se | -sw]\n      [-program path] [-timeout secs]");
	exit(1);
}


static void
init_x(struct xinfo *xi, int position, int area, int timeout)
{
	XSetWindowAttributes attr;
	Display *dpy = xi->dpy;
	int error, event;
	int screen;

	screen = DefaultScreen(dpy);

	if (position & south)
		xi->coord_y = DisplayHeight(dpy, screen) - area;
	if (position & east)
		xi->coord_x = DisplayWidth(dpy, screen) - area;

	attr.override_redirect = True;
	xi->win = XCreateWindow(dpy, DefaultRootWindow(dpy),
	    xi->coord_x, xi->coord_y, area, area, 0, 0, InputOnly,
	    CopyFromParent, CWOverrideRedirect, &attr);

	if (position != none) {
		XSelectInput(dpy, xi->win, EnterWindowMask|StructureNotifyMask
#if 0
			       |VisibilityChangeMask
#endif
		);
		XMapWindow(dpy, xi->win);
	}

	/*
	 * AFAICT, we need the event number for ScreenSaverNotify
	 * _always_ since it's the only way to distinguish whether
	 * we've been obscured by an external locking program or
	 * by another window and react according.
	 */
	if (XScreenSaverQueryExtension(dpy, &event, &error) == True) {
		xi->saver_event = event;

		XScreenSaverSelectInput(dpy, DefaultRootWindow(dpy),
		    ScreenSaverNotifyMask);
	} else
		warnx("XScreenSaver extension not available.%s",
		    timeout > 0 ? " Timeout disabled." : "");

	if (timeout > 0 && xi->saver_event) {
		XGetScreenSaver(dpy, &xi->saved_timeout, &xi->saved_interval,
		    &xi->saved_pref_blank, &xi->saved_allow_exp);

		XSetScreenSaver(dpy, timeout, 0, DontPreferBlanking,
		    DontAllowExposures);
		xi->saver_changed = 1;
	}
}


static void
close_x(struct xinfo *xi)
{
	if (xi->saver_changed)
		XSetScreenSaver(xi->dpy, xi->saved_timeout,
		    xi->saved_interval, xi->saved_pref_blank,
		    xi->saved_allow_exp);
	XDestroyWindow(xi->dpy, xi->win);
	XCloseDisplay(xi->dpy);
}


static void
action(struct xinfo *xi, char **args)
{
	pid_t pid, wpid;
	int status;

	switch (pid = fork()) {
	case -1:
		err(1, "fork");
	case 0:
		setsid();
		execv(*args, args);
		_exit(1);
	default:
		do {
			wpid = waitpid(pid, &status, 0);
		} while (wpid == -1 && errno == EINTR);
		if (wpid == -1)
			err(1, "waitpid");
		XSync(xi->dpy, True);
		break;
	}
}


static void
handler(int sig)
{
	int save_errno = errno;

	if (sig == SIGUSR1)
		sigflags |= XIDLE_LOCK;
	else
		sigflags |= XIDLE_DIE;

	(void)write(sigfd[1], "", 1);
	errno = save_errno;
}


static void
check_signals(struct xinfo *xi, char **args)
{
	sigset_t set, oset;
	sig_atomic_t flags;
	char buf[32];
	ssize_t n;

	sigemptyset(&set);
	sigaddset(&set, SIGINT);
	sigaddset(&set, SIGTERM);
	sigaddset(&set, SIGUSR1);
	if (sigprocmask(SIG_BLOCK, &set, &oset) == -1)
		err(1, "sigprocmask");

	for (;;) {
		n = read(sigfd[0], buf, sizeof(buf));
		if (n > 0)
			continue;
		if (n == -1 && errno == EINTR)
			continue;
		if (n == -1 &&
		    (errno == EAGAIN || errno == EWOULDBLOCK))
			break;
		if (n == -1)
			err(1, "read");
		break;
	}

	flags = sigflags;
	sigflags = 0;

	if (sigprocmask(SIG_SETMASK, &oset, NULL) == -1)
		err(1, "sigprocmask");

	if (flags & XIDLE_DIE) {
		close_x(xi);
		exit(0);
	}
	if (flags & XIDLE_LOCK)
		action(xi, args);
}

static void
wait_delay(int delay, struct xinfo *xi, char **args)
{
	struct timespec deadline, now;
	struct pollfd pfd;
	time_t sec;
	long nsec;
	int timeout, n;

	if (delay <= 0)
		return;

	if (clock_gettime(CLOCK_MONOTONIC, &deadline) == -1)
		err(1, "clock_gettime");

	deadline.tv_sec += delay;

	pfd.fd = sigfd[0];
	pfd.events = POLLIN;

	for (;;) {
		if (clock_gettime(CLOCK_MONOTONIC, &now) == -1)
			err(1, "clock_gettime");

		sec = deadline.tv_sec - now.tv_sec;
		nsec = deadline.tv_nsec - now.tv_nsec;

		if (nsec < 0) {
			sec--;
			nsec += 1000000000L;
		}

		if (sec < 0 || (sec == 0 && nsec == 0))
			break;

		if (sec > INT_MAX / 1000 ||
		    (sec == INT_MAX / 1000 &&
		    nsec > (INT_MAX % 1000) * 1000000L))
			timeout = INT_MAX;
		else
			timeout = sec * 1000 +
			    (nsec + 999999L) / 1000000L;

		n = poll(&pfd, 1, timeout);
		if (n == -1) {
			if (errno == EINTR)
				continue;
			err(1, "poll");
		}
		if (n == 0)
			continue;

		if (pfd.revents & (POLLERR|POLLHUP|POLLNVAL))
			errx(1, "signal pipe");

		if (pfd.revents & POLLIN)
			check_signals(xi, args);
	}
}

static int
str2pos(const char *src)
{
	static struct {
		char	*str;
		int	 pos;
	} s2p[] = {
		{ "ne", north|east },
		{ "nw", north|west },
		{ "se", south|east },
		{ "sw", south|west },
		{ "no", none       },
		{ NULL, 0	   }
	}, *s;

	for (s = s2p; s->str != NULL; s++)
		if (!strcmp(src, s->str))
			break;
	return (s->pos);
}


static Bool
getres(XrmValue *value, const XrmDatabase rdb, const char *rname,
    const char *cname)
{
	char fullres[PATH_MAX], fullclass[PATH_MAX], *type;

	snprintf(fullres, sizeof(fullres), "%s.%s", __progname, rname);
	snprintf(fullclass, sizeof(fullclass), "%s.%s", CLASS_NAME, cname);
	return (XrmGetResource(rdb, fullres, fullclass, &type, value));
}


static void
parse_opts(int argc, char **argv, Display **dpy, int *area, int *delay,
    int *timeout, int *position, char **args)
{
	const char *errstr;
	char **ap, *program = PATH_PROG;
	char *display, *p;
	XrmDatabase tdb, rdb = NULL;
	XrmValue value;

	XrmInitialize();

	/* Get command line values. */
	XrmParseCommand(&rdb, fopts, sizeof(fopts) / sizeof(fopts[0]),
	    __progname, &argc, argv);
	if (argc > 1)
		usage();

	display = (getres(&value, rdb, "display", "Display") == True) ?
	    (char *)value.addr : NULL;

	*dpy = XOpenDisplay(display);
	if (!*dpy) {
		errx(1, "Unable to open display %s", XDisplayName(display));
	}

	/* Get server resources database. */
	p = XResourceManagerString(*dpy);
	if (!p) {
		/* Get screen resources database. */
		p = XScreenResourceString(ScreenOfDisplay(*dpy,
		    DefaultScreen(*dpy)));
	}

	if (p) {
		tdb = XrmGetStringDatabase(p);
		XrmMergeDatabases(tdb, &rdb);
	}

	if (getres(&value, rdb, "area", "Area")) {
		*area = strtonum(value.addr, 1, INT_MAX, &errstr);
		if (errstr)
			errx(1, "area is %s: %s", errstr, value.addr);
	}
	if (getres(&value, rdb, "delay", "Delay")) {
		*delay = strtonum(value.addr, 0, INT_MAX, &errstr);
		if (errstr)
			errx(1, "delay is %s: %s", errstr, value.addr);
	}
	if (getres(&value, rdb, "position", "Position")) {
		*position = str2pos(value.addr);
		if (!*position)
			errx(1, "position is invalid: %s", value.addr);
	}
	if (getres(&value, rdb, "timeout", "Timeout")) {
		*timeout = strtonum(value.addr, 0, INT_MAX, &errstr);
		if (errstr)
			errx(1, "timeout is %s: %s", errstr, value.addr);
	}
	if (getres(&value, rdb, "program", "Program")) {
		/* Should be the last :) */
		program = (char *)value.addr;
	}

	if ((program = strdup(program)) == NULL)
		err(1, "strdup");

	for (ap = args; ap < &args[9] &&
	    (*ap = strsep(&program, " ")) != NULL;) {
		if (**ap != '\0')
			ap++;
	}
	*ap = NULL;
}


int
main(int argc, char **argv)
{
	char *args[10];
	int area = 2, delay = 2, timeout = 0;
	int position = north|west;
#ifndef DEBUG
	int fd;
#endif
	int i, n;
	struct sigaction sa;
	struct pollfd pfd[2];
	u_long last_serial = 0;

	parse_opts(argc, argv, &x.dpy, &area, &delay, &timeout,
	    &position, args);

#ifdef DEBUG
	printf("Area: %d\nDelay: %d\nPosition: %d\nTimeout: %d\n"
	    "Program: \"%s\"\n",
	    area, delay, position, timeout, args[0]);
#endif

	init_x(&x, position, area, timeout);

#ifndef DEBUG
	fd = open(_PATH_DEVNULL, O_RDWR);
	if (fd < 0)
		err(1, _PATH_DEVNULL);
	dup2(fd, STDIN_FILENO);
	dup2(fd, STDOUT_FILENO);
	dup2(fd, STDERR_FILENO);
	if (fd > 2)
		close(fd);
#endif

	if (pipe(sigfd) == -1)
		err(1, "pipe");

	for (i = 0; i < 2; i++) {
		if (sigfd[i] <= STDERR_FILENO) {
			n = fcntl(sigfd[i], F_DUPFD, STDERR_FILENO + 1);
			if (n == -1)
				err(1, "fcntl");
			close(sigfd[i]);
			sigfd[i] = n;
		}
		if (fcntl(sigfd[i], F_SETFL, O_NONBLOCK) == -1 ||
		    fcntl(sigfd[i], F_SETFD, FD_CLOEXEC) == -1)
			err(1, "fcntl");
	}

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = handler;
	sigemptyset(&sa.sa_mask);
	sigaddset(&sa.sa_mask, SIGINT);
	sigaddset(&sa.sa_mask, SIGTERM);
	sigaddset(&sa.sa_mask, SIGUSR1);
	if (sigaction(SIGINT, &sa, NULL) == -1 ||
	    sigaction(SIGTERM, &sa, NULL) == -1 ||
	    sigaction(SIGUSR1, &sa, NULL) == -1)
		err(1, "sigaction");

	if (pledge("stdio proc exec", NULL) == -1)
		err(1, "pledge");

	for (;;) {
		XEvent ev;
		u_long mask;

		if (sigflags)
			check_signals(&x, args);

		if (XPending(x.dpy) == 0) {
			pfd[0].fd = XConnectionNumber(x.dpy);
			pfd[0].events = POLLIN;
			pfd[1].fd = sigfd[0];
			pfd[1].events = POLLIN;

			n = poll(pfd, 2, -1);
			if (n == -1) {
				if (errno == EINTR)
					continue;
				err(1, "poll");
			}
			if (pfd[0].revents &
			    (POLLERR|POLLHUP|POLLNVAL))
				errx(1, "X connection");
			if (pfd[1].revents &
			    (POLLERR|POLLHUP|POLLNVAL))
				errx(1, "signal pipe");
			if (pfd[1].revents & POLLIN)
				check_signals(&x, args);

			continue;
		}

		XNextEvent(x.dpy, &ev);

#ifdef DEBUG
		printf("got event %d\n", ev.type);
#endif

		switch (ev.type) {
		case VisibilityNotify:
			/*
			 * If we got here and the current serial matches
			 * the one from saver_event, we're being obscured
			 * by a locking program. Disable further
			 * screen saver events and raises.
			 */
			if (ev.xvisibility.serial == last_serial)
				mask = 0;
			else
				mask = ScreenSaverNotifyMask;

			XScreenSaverSelectInput(x.dpy,
			    DefaultRootWindow(x.dpy), mask);

			if (mask)
				XMapRaised(x.dpy, x.win);

			XSync(x.dpy, True);
			break;

		case MapNotify:
			XMapRaised(x.dpy, x.win);
			break;

		case EnterNotify:
			wait_delay(delay, &x, args);

			XQueryPointer(x.dpy, x.win, &ev.xcrossing.root,
			    &ev.xcrossing.window,
			    &ev.xcrossing.x_root, &ev.xcrossing.y_root,
			    &ev.xcrossing.x, &ev.xcrossing.y,
			    &ev.xcrossing.state);

			/* Check it was for real. */
			if (ev.xcrossing.x_root < x.coord_x ||
			    ev.xcrossing.y_root < x.coord_y ||
			    ev.xcrossing.x_root > x.coord_x + area ||
			    ev.xcrossing.y_root > x.coord_y + area)
				break;
			action(&x, args);
			break;

		default:
			if (ev.type == x.saver_event) {
				XScreenSaverNotifyEvent *se =
				    (XScreenSaverNotifyEvent *)&ev;

				/* Take note of the serial for this event. */
				last_serial = se->serial;

				/*
				 * Was for real or due to terminal
				 * switching or a locking program?
				 */
				if (timeout > 0 && se->forced == False &&
    				    se->state == ScreenSaverOn)
					action(&x, args);
			}
			break;
		}
	}
}
