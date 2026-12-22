/* The printf family with floating point, in place of nxdk's pdclib, whose %f, %e and %g print nothing. The formatting is
 * third_party/printf (MIT: Marco Paland's printf, as eyalroz maintains it), whose functions end in an underscore; these
 * are the standard names over them. The link takes these before pdclib's (-force:multiple). */
#include <stdarg.h>
#include <stdio.h>

#include <printf/printf.h>

int vsnprintf(char *buffer, size_t count, const char *format, va_list args) { return vsnprintf_(buffer, count, format, args); }
int vsprintf(char *buffer, const char *format, va_list args) { return vsprintf_(buffer, format, args); }

int snprintf(char *buffer, size_t count, const char *format, ...)
{
	va_list args;
	va_start(args, format);
	const int n = vsnprintf_(buffer, count, format, args);
	va_end(args);
	return n;
}

int sprintf(char *buffer, const char *format, ...)
{
	va_list args;
	va_start(args, format);
	const int n = vsprintf_(buffer, format, args);
	va_end(args);
	return n;
}

static void put_to_file(char c, void *file) { fputc((unsigned char)c, (FILE *)file); }

int vfprintf(FILE *file, const char *format, va_list args) { return vfctprintf(put_to_file, file, format, args); }
int vprintf(const char *format, va_list args) { return vfctprintf(put_to_file, stdout, format, args); }

int fprintf(FILE *file, const char *format, ...)
{
	va_list args;
	va_start(args, format);
	const int n = vfctprintf(put_to_file, file, format, args);
	va_end(args);
	return n;
}

int printf(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	const int n = vfctprintf(put_to_file, stdout, format, args);
	va_end(args);
	return n;
}

/* printf.h declares it for printf_; nothing here calls that. */
void putchar_(char c) { fputc((unsigned char)c, stdout); }
