typedef struct FILE FILE; extern FILE *stderr; extern FILE *stdout; int fprintf(FILE*, const char*, ...); int printf(const char*, ...); int snprintf(char*, __SIZE_TYPE__, const char*, ...); int fflush(FILE*); int fputs(const char*, FILE*);
int puts(const char*); int putchar(int);
