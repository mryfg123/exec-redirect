# Shared settings for the whole package (compiler flags, include paths).
include $(srcdir)/common.mk

ACLOCAL_AMFLAGS = -I m4

SUBDIRS = src tests

pkgconfigdir = $(libdir)/pkgconfig
pkgconfig_DATA = exec-redirect.pc

execresourcedir = $(datadir)/exec-redirect
execresource_DATA = exec-redirect.sh

EXTRA_DIST = common.mk README.md exec-redirect.pc.in exec-redirect.sh.in

DISTCLEANFILES = exec-redirect.pc exec-redirect.sh
