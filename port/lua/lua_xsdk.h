/* Force-included into Lua's own files on the console. No shell there: os.execute() says so (as Lua does on iOS)
 * instead of linking newlib's system(), which needs fork and execve. */
#define l_system(cmd) ((cmd) == NULL ? 0 : -1)
