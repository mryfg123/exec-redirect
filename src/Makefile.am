# Shared settings for the whole package (compiler flags, include paths).
include $(top_srcdir)/common.mk

lib_LTLIBRARIES = libexec_redirect.la

libexec_redirect_la_SOURCES = exec_redirect.c shebang.c shebang.h
libexec_redirect_la_LDFLAGS = -module -avoid-version -shared

noinst_HEADERS = shebang.h
