#include "fcgi_stdio.h" /* fcgi library; put it first*/

#include <ctype.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "mysql.h"
#include "ghdb-cgi-bin.h"

/*
gcc add.c -o add.fcgi -I /usr/include -l:libfcgi.so -I /usr/include/mysql -l mysqlclient && chmod 755 add.fcgi

2026-11-18: sudo pmap -x 261560 | grep -e Address -e total, verified no memory leakage.

clear && cppcheck --enable=all --force --suppress=variableScope --suppress=missingIncludeSystem --suppress=*:*\/usr/include/stdlib.h --suppress=*:*\/usr/include/aarch64-linux-gnu/bits/stdlib-ldbl.h --suppress=*:*\/usr/include/aarch64-linux-gnu/bits/stdio-ldbl.h --suppress=*:*\/usr/include/aarch64-linux-gnu/bits/stdio.h --suppress=*:*\/usr/include/aarch64-linux-gnu/bits/byteswap.h --suppress=*:*\/usr/include/aarch64-linux-gnu/bits/uintn-identity.h -I /usr/include -I /usr/include/linux -I /usr/include/mysql -I /usr/lib/gcc/aarch64-linux-gnu/13/include -I /usr/include/aarch64-linux-gnu/ --checkers-report=checker_report.txt add.c
*/

int main(int argc, char const *argv[])
{
	int i;

	const char *file_buffer = NULL;
	const char *file_name = "/var/www/html/ghdbform.html";
	char *pointer = NULL;
	char *temp_buffer = NULL;

	int n = 0;

	debug = getenv("GHDB_DEBUG") == NULL ? 0 : atoi(getenv("GHDB_DEBUG"));

	if (debug > 1) dprintf(2, "%s: loaded. PID=%d\n", argv[0], getpid());

	/*
		Get the HTML template
	*/
	file_buffer = get_asset(file_name);

	if (debug > 1) dprintf(2, "%s: initialized. PID=%d\n", argv[0], getpid());

	/*
		FCGI response loop.
	*/
	n = FCGI_Accept();
	if (debug > 0) fprintf(stderr, "FCGI_Accept=%d\n", n);
	while (n >= 0)
	{
		temp_buffer = malloc(strlen(file_buffer) + 1);
		if (temp_buffer == NULL) 
		{
			fprintf(stderr, "Failed to allocate %ld bytes of memory for temp_buffer.\n", strlen(file_buffer) + 1);
			exit(EXIT_FAILURE);
		}
		strcpy(temp_buffer, file_buffer);

		for (i=0; i<NUM_FIELDS; i++)
		{
			pointer = strrep(temp_buffer, fields[i].cb, "");
			free(temp_buffer);
			temp_buffer = pointer;
		}
		pointer = strrep(temp_buffer, "{submit}", "Insert");
		free(temp_buffer);
		temp_buffer = pointer;
		pointer = strrep(temp_buffer, "/cgi-bin/action.cgi", "/fcgi/insert.fcgi");
		free(temp_buffer);
		temp_buffer = pointer;
		pointer = strrep(temp_buffer, "/cgi-bin/select.cgi", "/fcgi/select.fcgi");
		free(temp_buffer);
		temp_buffer = pointer;

		printf("Content-Type:text/html;charset=iso-8859-1\n\n");
		puts(temp_buffer);
		free(temp_buffer);

		n = FCGI_Accept();
		if (debug > 0) fprintf(stderr, "FCGI_Accept=%d\n", n);
	}

	return 0;
}