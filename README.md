# xidle

`xidle(1)` is a small X11 utility that runs a program when the mouse
pointer enters a designated screen corner or when the X11 screen saver
timeout expires.

This is a portable fork of the OpenBSD xidle sources, with local
improvements to process handling, screen saver restoration, signal
handling and portability.

It is kept in sync with OpenBSD CVS.

## Supported platforms

* OpenBSD, NetBSD, FreeBSD
* Linux
* Solaris
* macOS

More may be added by adjusting the configure script, and optionally
adding the required support in `compat/`.

## Requirements

- X11
- XScreenSaver extension (Xss)
- A C compiler and make

## Building

Run:

    ./configure
    make

To install:

    make install

Some options may be selected at configure time:

* `--prefix=/usr/local` installation prefix
* `--with-x11=/usr/X11R6` path to Xorg files.
* `--with-lock-program=/usr/X11R6/bin/xlock` preferred lock program.
* `--enable-debug` debug info.

## Usage

    xidle [-area pixels] [-delay secs] [-display host:dpy] \
          [-no | -ne | -nw | -se | -sw] \
          [-program path] [-timeout secs]

By default, `xidle` activates when the pointer enters the
upper-left corner and executes `$PREFIX/bin/xlock`.

The `-program` option specifies the program to execute. The
`-timeout` option enables activation after the X11 screen saver
timeout expires.

## Configuration

Options can also be specified through the X resource database.

The resource class is `XIdle`.

For example:

    xidle.area:       2
    xidle.delay:      2
    xidle.position:   nw
    xidle.program:    /usr/local/bin/xlock
    xidle.timeout:    0
