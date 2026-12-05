/*
 * erun.c - tiny exec(3) front end used by the integration tests
 *
 * It exists so that the exec call which triggers the redirection happens in
 * a process that really has the library preloaded.  A shell would fork and
 * exec the script itself, which is fine too, but this keeps the test free of
 * shell specific behaviour.
 */

#include <stdio.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: erun PROGRAM [ARG...]\n");
		return 2;
	}
	execvp(argv[1], argv + 1);
	perror("execvp");
	return 127;
}
