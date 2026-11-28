#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* Trim white space from the beginning and the end of a string by
 * moving pointer and null termination. String may be shorter but the
 * stard address should remain the same so free() should not barf. */
char *trimwhitespace(char *str)
{
	char *frontp = str;
	char *endp = NULL;
	
	if(str == NULL) 
		return NULL;
	
	if(str[0] == '\0') 
		return str;
	
	// Move frontp to the first non-whitespace character.
	while(*frontp && isspace((unsigned char)*frontp)) {
		++frontp;
	}
	
	// All-whitespace string: clear to empty string safely.
	if(*frontp == '\0') {
		str[0] = '\0';
		return str;
	}
	
	// Move endp to the last non-whitespace character.
	endp = frontp + strlen(frontp) - 1;
	while(endp > frontp && isspace((unsigned char)*endp)) {
		--endp;
	}
	*(endp + 1) = '\0';
	
	// Shift the string so that it starts at str so that if it's
	// dynamically allocated, we can still free it on the returned pointer.
	if(frontp != str) {
		memmove(str, frontp, (size_t)(endp - frontp) + 2);
	}

	// Return the pointer
	return str;
}


/* Convert a given string to upper case and then return a pointer to
 * the same string. Original string will be overwritten and lost. */
char *strupr(char *s)
{
	char *p = s;
	if(s == NULL)
		return NULL;
	while(*s) {
		*s = (char)toupper((unsigned char)*s);
		s++;
	}
	return p;
}

/* Convert a given string to lower case and then return a pointer to
 * the same string. Original string will be overwritten and lost. */
char *strlwr(char *s)
{
	char *p = s;
	if(s == NULL)
		return NULL;
	while(*s) {
		*s = (char)tolower((unsigned char)*s);
		s++;
	}
	return p;
}
