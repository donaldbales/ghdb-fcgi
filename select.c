#include "fcgi_stdio.h" /* fcgi library; put it first*/

#include <ctype.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "mysql.h"
#include "ghdb-cgi-bin.h"
/*
gcc select.c -o select.fcgi -I /usr/include -l:libfcgi.so -I /usr/include/mysql -l mysqlclient && chmod 755 select.fcgi

cat Apple.select | env CONTENT_LENGTH=`stat -c %s Apple.select` ./select.fcgi
cat Empty.select | env CONTENT_LENGTH=`stat -c %s Empty.select` ./select.fcgi

2026-11-19: Fixed. sudo pmap -x 269398 | grep -e Address -e total, no memory leaks.
*/

static void handle_sigint(int sig) {
	dprintf(2, "select: handle_sigint(): sig=%d\n", sig);
	fsync(2);
	sleep(3);
	exit(0);
}

int main(int argc, char const *argv[])
{
	// Register the signal handler
	signal(SIGINT, handle_sigint);

	int i = 0;

	int key_values_length = 0;
	struct KEY_VALUE *key_values = NULL;

	char **values = NULL;
	int field_index = 0;
	int values_index = 0;
	int values_length = 0;
	char *temp = NULL;

	char *order = " order by 1";
	char *sql = NULL;
	int order_length = strlen(order);
	//int select_length = strlen(ghdb_select);
	int where_length = 0;

	MYSQL *mysql = NULL;
	MYSQL_STMT *stmt = NULL;

	MYSQL_BIND *bind_params = NULL;
	bool *bind_param_is_null = NULL;
	char *bind_param_buffer = NULL;
	long unsigned *bind_param_length = NULL;
	int bind_params_index = 0;
	int bind_params_length = 0;
/*
	MYSQL_BIND bind_params[NUM_FIELDS];
	bool bind_param_is_null[NUM_FIELDS];
	char bind_param_buffer[NUM_FIELDS][2001];
	long unsigned bind_param_length[NUM_FIELDS];
	int bind_params_index = 0;
*/
	MYSQL_BIND *bind_results = NULL;
	bool *bind_result_is_nulls = NULL;
	char **bind_result_buffers = NULL;
	unsigned long *bind_result_lengths = NULL;
	bool *bind_result_errors = NULL;
/*
	MYSQL_BIND bind_results[NUM_FIELDS];
	bool bind_result_is_nulls[NUM_FIELDS];
	char bind_result_buffers[NUM_FIELDS][2001];
	unsigned long bind_result_lengths[NUM_FIELDS];
	bool bind_result_errors[NUM_FIELDS];
*/
	char *row = NULL;
	int row_length = 0;

	char *file_buffer = NULL;
	char *file_name = "/var/www/html/ghdblist.html";
	char *pointer = NULL;
	char *temp_buffer = NULL;

	int alt = 0;

	int n = 0;

	debug = getenv("GHDB_DEBUG") == NULL ? 0 : atoi(getenv("GHDB_DEBUG"));

	if (debug > 1) dprintf(2, "%s: loaded.\n", argv[0]);

	/*
		Get the HTML template
	*/
	file_buffer = get_asset(file_name);

	/*
		Get a connection to MySQL
	*/
	mysql = get_mysql_connection();
	if (mysql == NULL)
	{
		dprintf(2, "%s: Failed to acquire a MySQL connection.\n", argv[0]);
		fsync(2);
		exit(EXIT_FAILURE);
	}

	if (debug > 1) dprintf(2, "%s: initialized.\n", argv[0]);

	/*
		FCGI response loop.
	*/
	n = FCGI_Accept();
	if (debug > 0) fprintf(stderr, "FCGI_Accept=%d\n", n);
	while (n >= 0)
	{
		// check the connection
		i = mysql_ping(mysql);
		if (i != 0)
		{
			dprintf(2, "Lost MySQL connection, i=%d\n", i);
			fsync(2);
			sleep(1);
			exit(EXIT_FAILURE);
		}
		/*
			Get the POST key value pairs
		*/
		key_values_length = 0;
		values_length = 0;
		key_values = get_post_data(&key_values_length);
		if (debug > 0) fprintf(stderr, "key_values_length=%d\n", key_values_length);
		if (key_values_length > 0)
		{		
			values = malloc(sizeof(char *) * NUM_FIELDS);
			if (values == NULL)
			{
				fprintf(stderr, "Failed to allocate values memory.\n");
				fflush(stderr);
				fsync(2);
				exit(EXIT_FAILURE);
			}
			memset(values, '\0', sizeof(char *) * NUM_FIELDS);
			for (i = 0; i < NUM_FIELDS; i++)
			{
				//values[i] = malloc(sizeof(char) * 2001);
				*(values + i) = malloc(sizeof(char) * 2001);
				if (*(values + i) == NULL)
				//if (values[i] == NULL)
				{
					fprintf(stderr, "Failed to allocate value memory.\n");
					fflush(stderr);
					fsync(2);
					exit(EXIT_FAILURE);
				}
				memset(*(values + i), '\0', sizeof(char) * 2001);
				strcpy(*(values + i), "");
				//memset(values[i], 0, sizeof(char) * 2001);
				//strcpy(values[i], "");
			}
			for (i = 0; i < key_values_length; i++)
			{
				field_index = get_field_index((key_values + i)->key);
				if (debug > 0) fprintf(stderr, "field_index=%d\n", field_index);
				if (field_index > -1)
				{
					values_length++;
					temp = url_decode((key_values + i)->value);
					strcpy(*(values + field_index), temp);
					//strcpy(values[field_index], temp);
					free(temp); 
					if (debug > 0) fprintf(stderr, "*(values + %d)=\"%s\"\n", field_index, *(values + field_index));
				} 
			}
		}
		if (debug > 0) fprintf(stderr, "key_values=%p\n", key_values);

		/*
			Create a prepared SELECT statement
		*/
		if (debug > 0) fprintf(stderr, "Initialize a new prepared SELECT statement.\n");
		stmt = mysql_stmt_init(mysql);
		if (mysql_stmt_errno(stmt) != 0)
		{
			fprintf(stderr, "%s\n", mysql_stmt_error(stmt));
			fflush(stderr);
			fsync(2);
			exit(EXIT_FAILURE);
		}
		if (debug > 0) fprintf(stderr, "New prepared statement: %p\n", stmt);

		if (debug > 0) fprintf(stderr, "Calculate the where clause length.\n");
		where_length = 0;
		if (values != NULL)
		{
			for (i = 0; i < NUM_FIELDS; i++)
			{
				if (strlen(values[i] /* *(values + i) */) > 0)
				{
					if (strstr(values[i] /* *(values + i) */, "%") == NULL)
					{
						// it's an equal statement
						// the column name: strlen(fields[i].n)
						// space between the operator: 1
						// equal operator: 1
						// space between the parameter: 1
						// the parameter place holder, ?: 1
						// where_length > 0 means there's an " and ": 5
						where_length += (where_length == 0 ? 0 : 5) + strlen(fields[i].n) + 4;
					}
					else
					{
						// it's a like statement
						// the column name: strlen(fields[i].n)
						// space between the operator: 1
						// like operator: 4
						// space between the parameter: 1
						// the parameter place holder, ?: 1
						// where_length > 0 means there's an " and ": 5
						where_length += (where_length == 0 ? 0 : 5) + strlen(fields[i].n) + 7;
					}
				}
			}
		}
		if (debug > 0) fprintf(stderr, "Where clause length=%d\n", where_length);

		sql = malloc(strlen(ghdb_select) + where_length + order_length + 100); // includes room for 1 = 1
		if (sql == NULL)
		{
			fprintf(stderr, "Failed to allocate sql memory.\n");
			fflush(stderr);
			fsync(2);
			exit(EXIT_FAILURE);
		}
		strcpy(sql, ghdb_select);

		if (where_length > 0)
		{
			values_index = -1;
			for (i = 0; i < NUM_FIELDS; i++)
			{
				if (strlen(values[i] /* *(values + i) */) > 0)
				{
					if (strstr(values[i] /* *(values + i) */, "%") == NULL)
					{
						if (debug > 0) fprintf(stderr, "It's an equal statement.\n");
						// the column name: strlen(fields[i].n)
						// space between the operator: 1
						// equal operator: 1
						// space between the parameter: 1
						// the parameter place holder, ?: 1
						// where_length > 0 means there's an " and ": 5
						values_index++;
						if (values_index > 0)
						{
							strcat(sql, " and ");
						} 
						strcat(sql, fields[i].n);
						strcat(sql, " = ?");
					}
					else
					{
						if (debug > 0) fprintf(stderr, "It's a like statement.\n");
						// the column name: strlen(fields[i].n)
						// space between the operator: 1
						// like operator: 4
						// space between the parameter: 1
						// the parameter place holder, ?: 1
						// where_length > 0 means there's an " and ": 5
						values_index++;
						if (values_index > 0)
						{
							strcat(sql, " and ");
						} 
						strcat(sql, fields[i].n);
						strcat(sql, " like ?");
					}
				}
			}
		}
		else
		{
			strcat(sql, "1 = 1");
		}
		strcat(sql, order);
		if (debug > 0) dprintf(2, "sql=\"%s\"\n", sql);

		if (debug > 0) fprintf(stderr, "Prepare the statement.\n");

		stmt = mysql_stmt_init(mysql);
		if (stmt == NULL)
		{
			dprintf(2, "Failed to initialize a statement.\n");
			fsync(2);
			exit(EXIT_FAILURE);
		}

		i = mysql_stmt_prepare(stmt, sql, strlen(sql));
		if (debug > 0) dprintf(2, "prepare result i=%d.\n", i);

		if (mysql_stmt_errno(stmt) != 0)
		{
			fprintf(stderr, "%s\n", mysql_stmt_error(stmt));
			fflush(stderr);
			fsync(2);
			exit(EXIT_FAILURE);
		}

		if (where_length > 0)
		{
			bind_params = (struct MYSQL_BIND *)malloc(sizeof(struct MYSQL_BIND) * values_length);
			if (bind_params == NULL)
			{
				fprintf(stderr, "Failed to allocate bind_params memory.\n");
				fflush(stderr);
				fsync(2);
				exit(EXIT_FAILURE);
			}
			memset(bind_params, 0, sizeof(struct MYSQL_BIND) * values_length);
			if (debug > 0) fprintf(stderr, "bind_params=%p\n", bind_params);
			bind_params_index = -1;
			bind_params_length = 0;
			for (i = 0; i < NUM_FIELDS; i++)
			{
				if (strlen(values[i] /* *(values + i) */) > 0)
				{
					if (debug > 0) fprintf(stderr, "Initialize the bind_params structure for %s.\n", fields[i].n);

					if (debug > 0) fprintf(stderr, "Allocate bind_param_buffer memory for %s.\n", values[i] /* *(values + i) */);
					bind_param_buffer = malloc(strlen(values[i] /* *(values + i) */) + 1);
					if (bind_param_buffer == NULL)
					{
						fprintf(stderr, "Failed to allocate bind_param_buffer memory.\n");
						fflush(stderr);
						fsync(2);
						exit(EXIT_FAILURE);
					}
					strcpy(bind_param_buffer, values[i] /* *(values + i) */);

					if (debug > 0) fprintf(stderr, "Allocate bind_param_length memory for %ld.\n", strlen(values[i] /* *(values + i) */));
					bind_param_length = malloc(sizeof(unsigned long int));
					if (bind_param_length == NULL)
					{
						fprintf(stderr, "Failed to allocate bind_param_length memory.\n");
						fflush(stderr);
						fsync(2);
						exit(EXIT_FAILURE);
					}
					*(bind_param_length) = strlen(values[i] /* *(values + i) */);

					if (debug > 0) fprintf(stderr, "Allocate bind_param_is_null memory for %d.\n", (*(bind_param_length) == 0) ? 1 : 0);
					bind_param_is_null = malloc(sizeof(int));
					if (bind_param_is_null == NULL)
					{
						fprintf(stderr, "Failed to allocate bind_param_is_null memory.\n");
						fflush(stderr);
						fsync(2);
						exit(EXIT_FAILURE);
					}
					*(bind_param_is_null) = (*(bind_param_length) == 0) ? 1 : 0;

					bind_params_index++;
					bind_params_length++;
					(bind_params + bind_params_index)->buffer_type = fields[i].mst;
					(bind_params + bind_params_index)->buffer = bind_param_buffer;
					(bind_params + bind_params_index)->length = bind_param_length;
					(bind_params + bind_params_index)->is_null = bind_param_is_null;
				}
			}
/*
		bind_params_index = -1;
		if (where_length > 0)
		{
			//dprintf(2, "sizeof(MYSQL_BIND)=%ld\n", sizeof(MYSQL_BIND));
			//dprintf(2, "sizeof(bind_params)=%ld\n", sizeof(bind_params));
			memset(bind_params, '\0', sizeof(bind_params));
			for (i = 0; i < NUM_FIELDS; i++)
			{
				strcpy(bind_param_buffer[i], values[i]);
				bind_param_length[i] = strlen(values[i]);
				bind_param_is_null[i] = bind_param_length[i] == 0 ? (bool)1 : (bool)0;

				bind_params_index++;
				bind_params[bind_params_index].buffer_type = fields[i].mst;
				bind_params[bind_params_index].buffer = &bind_param_buffer[i];
				bind_params[bind_params_index].length = &bind_param_length[i];
				bind_params[bind_params_index].is_null = &bind_param_is_null[i];
			}
*/
			if (debug > 0) fprintf(stderr, "Bind the parameters.\n");
			mysql_stmt_bind_param(stmt, bind_params);
			if (mysql_stmt_errno(stmt) != 0)
			{
				fprintf(stderr, "%s\n", mysql_stmt_error(stmt));
				fflush(stderr);
				fsync(2);
				exit(EXIT_FAILURE);
			}
		}

		if (debug > 0) fprintf(stderr, "Execute the prepared statement.\n");
		i = mysql_stmt_execute(stmt);
		if (debug > 0) fprintf(stderr, "i=%d\n", i);
		if (mysql_stmt_errno(stmt) != 0)
		{
			fprintf(stderr, "%s\n", mysql_stmt_error(stmt));
			fflush(stderr);
			fsync(2);
			exit(EXIT_FAILURE);
		}

		/*
			Initialize the results memory
		*/
		if (debug > 0) fprintf(stderr, "Initialize the bind result arrays.\n");
		bind_result_errors = malloc(sizeof(bool *) * NUM_FIELDS);
		if (bind_result_errors == NULL)
		{
			fprintf(stderr, "Failed to allocate bind_result_errors memory.\n");
			fflush(stderr);
			fsync(2);
			exit(EXIT_FAILURE);
		}
		for (i = 0; i < NUM_FIELDS; i++)
		{
			*(bind_result_errors + i) = (bool) 0;
		}

		bind_result_is_nulls = malloc(sizeof(bool *) * NUM_FIELDS);
		if (bind_result_is_nulls == NULL)
		{
			fprintf(stderr, "Failed to allocate bind_result_is_nulls memory.\n");
			fflush(stderr);
			fsync(2);
			exit(EXIT_FAILURE);
		}
		for (i = 0; i < NUM_FIELDS; i++)
		{
			*(bind_result_is_nulls + i) = (bool) 0;
		}

		bind_result_buffers = malloc(sizeof(char *) * NUM_FIELDS);
		if (bind_result_buffers == NULL)
		{
			fprintf(stderr, "Failed to allocate bind_result_buffers memory.\n");
			fflush(stderr);
			fsync(2);
			exit(EXIT_FAILURE);
		}
		for (i = 0; i < NUM_FIELDS; i++)
		{
			*(bind_result_buffers + i) = malloc(sizeof(char) * 2001);
			if (*(bind_result_buffers + i) == NULL)
			{
				fprintf(stderr, "Failed to allocate bind_result_buffer memory.\n");
				fflush(stderr);
				fsync(2);
				exit(EXIT_FAILURE);
			}
			strcpy(*(bind_result_buffers + i), "");
		}

		bind_result_lengths = malloc(sizeof(unsigned long *) * NUM_FIELDS);
		if (bind_result_lengths == NULL)
		{
			fprintf(stderr, "Failed to allocate bind_result_lengths memory.\n");
			fflush(stderr);
			fsync(2);
			exit(EXIT_FAILURE);
		}
		for (i = 0; i < NUM_FIELDS; i++)
		{
			*(bind_result_lengths + i) = (unsigned long) 0;
		}

		if (debug > 0) fprintf(stderr, "Initialize the bind results.\n");
		bind_results = malloc(sizeof(struct MYSQL_BIND) * NUM_FIELDS);
		if (bind_results == NULL)
		{
			fprintf(stderr, "Failed to allocate bind_results memory.\n");
			fflush(stderr);
			fsync(2);
			exit(EXIT_FAILURE);
		}
		memset(bind_results, 0, sizeof(struct MYSQL_BIND) * NUM_FIELDS);
		if (debug > 0) fprintf(stderr, "bind_results=%p\n", bind_results);

		for (i = 0; i < NUM_FIELDS; i++)
		{
			if (debug > 0) fprintf(stderr, "Initialize the bind_results structure for %s.\n", fields[i].n);
			(bind_results + i)->buffer_type = fields[i].mst;
			(bind_results + i)->buffer = *(bind_result_buffers + i); 
			(bind_results + i)->buffer_length = 2001; 
			(bind_results + i)->length = (bind_result_lengths + i);
			(bind_results + i)->is_null = (bind_result_is_nulls + i);
			(bind_results + i)->error = (bind_result_errors + i);
			if (debug > 0) fprintf(stderr, "End of bind result structure for %s.\n", fields[i].n);
		}

		/*
		for (i = 0; i < NUM_FIELDS; i++)
		{
			if (debug > 0) fprintf(stderr, "Initialize the bind_results structure for %s.\n", fields[i].n);
			bind_results[i].buffer_type = fields[i].mst;
			bind_results[i].buffer = &bind_result_buffers[i]; 
			bind_results[i].buffer_length = 2001; 
			bind_results[i].length = &bind_result_lengths[i];
			bind_results[i].is_null = &bind_result_is_nulls[i];
			bind_results[i].error = &bind_result_errors[i];
			if (debug > 0) fprintf(stderr, "End of bind result structure for %s.\n", fields[i].n);
		}
		*/

		if (debug > 0) fprintf(stderr, "Bind the parameters.\n");
		mysql_stmt_bind_result(stmt, bind_results);
		if (mysql_stmt_errno(stmt) != 0)
		{
			fprintf(stderr, "%s\n", mysql_stmt_error(stmt));
			fflush(stderr);
			fsync(2);
			exit(EXIT_FAILURE);
		}
		else
		{
			if (debug > 0) fprintf(stderr, "Successfully bound the bind_results parameters\n");
		}

		row = (char *)malloc(sizeof(char) * 700);
		if (row == NULL)
		{
			fprintf(stderr, "Failed to allocate row memory.\n");
			fflush(stderr);
			fsync(2);
			exit(EXIT_FAILURE);
		}
		strcpy(row, "\n");
		alt = 0;
		for (;;)
		{
			if (debug > 0) fprintf(stderr, "\nFetch results\n");
			i = mysql_stmt_fetch(stmt);

			//if (i == 1 ...
			if (mysql_stmt_errno(stmt) != 0)
			{
				fprintf(stderr, "%s\n", mysql_stmt_error(stmt));
				exit(EXIT_FAILURE);
			}

			if (i == MYSQL_NO_DATA)
			{
				if (debug > 0) fprintf(stderr, "MYSQL_NO_DATA, i=%d\n", i);
				break;
			}

			row_length = strlen(row) + 700;
			row = (char *)realloc(row, sizeof(char) * row_length);
			if (row == NULL)
			{
				fprintf(stderr, "Failed to reallocate row memory.\n");
				exit(EXIT_FAILURE);
			}
			strcat(row, "\t\t\t<tr");
			if (alt % 2 == 0)
			{
				strcat(row, " style=\"background-color:LightGray;\"");
			}
			strcat(row, "><td align=\"left\" width\"260px\">");
			strcat(row, bind_result_buffers[PLANT_NAME_FIELD]);
			strcat(row, "</td><td align=\"left\" width\"260px\">");
			strcat(row, bind_result_is_nulls[LATIN_NAME_FIELD] ? "" : bind_result_buffers[LATIN_NAME_FIELD]);
			strcat(row, "</td><td align=\"right\" width=\"40px\">");
			strcat(row, "<form action=\"/fcgi/delete.fcgi\" method=\"post\">");
			strcat(row, "<input id=\"plant_name\" name=\"plant_name\" type=\"hidden\" value=\"");
			strcat(row, bind_result_buffers[PLANT_NAME_FIELD]);
			strcat(row, "\">");
			strcat(row, "<input type=\"submit\" value=\"Delete\"></form>");
			strcat(row, "</td><td align=\"left\" width=\"40px\">");
			strcat(row, "<form action=\"/fcgi/edit.fcgi\" method=\"post\">");
			strcat(row, "<input id=\"plant_name\" name=\"plant_name\" type=\"hidden\" value=\"");
			strcat(row, bind_result_buffers[PLANT_NAME_FIELD]);
			strcat(row, "\">");
			strcat(row, "<input type=\"submit\" value=\"&nbsp;Edit&nbsp;&nbsp;\"></form>");
			strcat(row, "</td></tr>\n");
			if (debug > 0) fprintf(stderr, "strlen(row)=%ld\n", strlen(row));
			alt++;
		}
		if (debug > 0) dprintf(2, "strlen(row)=%ld, \"%s\"\n", strlen(row), row);

		// Now send the form.
		temp_buffer = malloc(strlen(file_buffer) + 1);
		if (temp_buffer == NULL) 
		{
			printf("Failed to allocate %ld bytes of memory for temp_buffer.\n", strlen(file_buffer) + 1);
			exit(EXIT_FAILURE);
		}
		strcpy(temp_buffer, file_buffer);

		pointer = strrep(temp_buffer, "<!--LIST-->", row);
		free(temp_buffer);
		temp_buffer = pointer;

		pointer = strrep(temp_buffer, "<!--MSG-->", "&nbsp;");
		free(temp_buffer);
		temp_buffer = pointer;

		pointer = strrep(temp_buffer, "/cgi-bin/add.cgi", "/fcgi/add.fcgi");
		free(temp_buffer);
		temp_buffer = pointer;

		pointer = strrep(temp_buffer, "/cgi-bin/find.cgi", "/fcgi/find.fcgi");
		free(temp_buffer);
		temp_buffer = pointer;

		printf("Content-Type:text/html;charset=iso-8859-1\n\n");
		puts(temp_buffer);
		fflush(stdout);
		free(temp_buffer);

		if (debug > 0) fprintf(stderr, "Close the prepared statement:%p\n", stmt);
		mysql_stmt_close(stmt);
		if (mysql_stmt_errno(stmt) != 0)
		{
			fprintf(stderr, "%s\n", mysql_stmt_error(stmt));
			exit(EXIT_FAILURE);
		}
		stmt = NULL;

		if (debug > 0) fprintf(stderr, "Done.\n");
		fflush(stderr);
		fsync(2);

		/*
			Clean up dynamically allocated memory
		*/
		free(row);
		row = NULL;

		if (bind_results != NULL)
		{
			for (i = NUM_FIELDS - 1; i > -1; i--)
			{
				free(*(bind_result_buffers + i));
			}
			free(bind_result_errors);
			bind_result_errors = NULL;
			free(bind_result_is_nulls);
			bind_result_is_nulls = NULL;
			free(bind_result_buffers);
			bind_result_buffers = NULL;
			free(bind_result_lengths);
			bind_result_lengths = NULL;
			free(bind_results);
			bind_results = NULL;
		}

		if (bind_params != NULL)
		{
			for (i = bind_params_length - 1; i  > -1; i--)
			{
				free((bind_params + i)->buffer);
				free((bind_params + i)->is_null);
				free((bind_params + i)->length); // same address as (bind_params + i)
			}
			bind_params = NULL;
		}

		free(sql);
		sql = NULL;

		if (values != NULL)
		{
			for (i = NUM_FIELDS - 1; i > -1; i--)
			{
				free(*(values + i)); // same address as (values + i)?
//				free(values[i]);
			}
			free(values);
			values = NULL;
		}

		if (key_values != NULL)
		{
			for (i = values_length - 1; i > -1; i--)
			{
				free((key_values + i)->value);
				free((key_values + i)->key); // same address as (key_values + i)
			}
			free(key_values);
			key_values = NULL;
		}

		n = FCGI_Accept();
		if (debug > 0) fprintf(stderr, "FCGI_Accept=%d\n", n);
	} // while

	if (debug > 0) fprintf(stderr, "Close the mysql connection:%p\n", mysql);
	mysql_close(mysql);
	fflush(stderr);

	return 0;
}