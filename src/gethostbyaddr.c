/**********************************************************************
 * gethostbyaddr.c
 *
 * Anders "Ichimusai" Sikvall
 * anders@sikvall.se
 *
 * This source file is part of the ipta package and is maintained by
 * the package owner, see http://ichimusai.org/ipta/ for more info
 * about this. Any changes, patches, diffs etc that you would like to
 * offer should be sent by email to ichi@ichimusai.org for review
 * before they will be applied to the main code base.
 *
 * As usual this software is offered "as is" and placed in the public
 * domain. You are free to copy, modify, spread and make use of this
 * software. For the terms and conditions for this software you should
 * refer to the "LICENCE" file in the source directory or run a
 * compiled binary with the "--licence" option which will display the
 * licence.
 *
 * Any modifications to this source MUST retain this header. You are
 * however allowed to add below your own changes and redistribute, as
 * long as you do not violate any terms and condition in the LICENCE.
 **********************************************************************/

#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include "ipta.h"

/* TODO
 * 
 * The idea here is to flesh it out with the dns_cache functions so that we
 * can fetch names directly from the cache instead for requesting it from the
 * DNS subsystem every time.
 *
 * This should be added before the Release-V0.3
 */

char *dns_host_trim(char *s, int maxlen) 
{
	size_t len;

	if(!s || maxlen <= 0)
		return s;

	len = strlen(s);
	if(len > (size_t)maxlen) {
		memmove(s, s + (len - (size_t)maxlen), (size_t)maxlen + 1);
		s[0] = '*';
	}
	return s;
}
	


/***********************************************************************
 * Get host by address
 * 
 * ip_address      const char * The string containing the IP address in dotted format
 *                              that is 192.168.0.1
 * hostname        char *       A pointer to a char where hostname will be stored,
 *                              watch your buffer overruns here and make sure you
 *                              use the maxlen feature, thanks.
 * maxlen          int          Maximum length of hostname, it is truncated from the
 *                              beginning so that important hostnames, networks and
 *                              tld is preserved.
 ***********************************************************************/

int get_host_by_addr(const char *ip_address, char *hostname, int maxlen, 
		     struct ipta_db_info *db) {
	struct sockaddr_in ip4addr;
	char host[NI_MAXHOST];        // Holding hostname
	char service[NI_MAXSERV];     // Holding service
	int retval = RETVAL_OK;
	int dns_reply = 0;
	int ttl;

	if(!ip_address || !hostname || maxlen <= 0)
		return RETVAL_ERROR;

	if(maxlen >= HOSTNAME_MAX_LEN)
		maxlen = HOSTNAME_MAX_LEN - 1;

	ttl = (db && db->ttl > 0) ? db->ttl : DEFAULT_DNS_TTL;

	// Check if the answer is in the cache
	if(db) {
		retval = dns_cache_get(db, ip_address, host, sizeof(host), ttl);
		if(retval == RETVAL_OK) {
			int is_numeric = (strcmp(host, ip_address) == 0);
			dns_host_trim(host, maxlen);
			snprintf(hostname, (size_t)maxlen + 1, "%s", host);
			return is_numeric ? RETVAL_NONAME : RETVAL_OK;
		}
	}
	
	// Not found in cache, try to look it up
	memset(&ip4addr, 0, sizeof(struct sockaddr_in));
	
	// Set protocol and type of request
	ip4addr.sin_family = AF_INET;
	ip4addr.sin_port = htons(0);
	
	// Convert the address from string to AF_INET proper address and populate structure with it.
	if(inet_pton(AF_INET, ip_address, &ip4addr.sin_addr) != 1) {
		snprintf(hostname, (size_t)maxlen + 1, "%s", ip_address);
		return RETVAL_NONAME;
	}
	
	// Call the DNS subsystem; NI_NAMEREQD ensures unresolved IPs return an error
	dns_reply = getnameinfo((struct sockaddr *) &ip4addr, sizeof(struct sockaddr_in), 
				host, NI_MAXHOST, service, NI_MAXSERV,
				NI_NUMERICSERV | NI_NAMEREQD);
	
	// If we got a name then we copy the name to maxlen characters into the
	// hostname pointer provided by the call.
	if (dns_reply == 0) {
		// Record found, put it in the cache, or if exists update it
		if(db) {
			retval = dns_cache_add(db, ip_address, host);
			if(retval)
				fprintf(stderr, "! Warning, failed to add new hostname to cache.\n");
		}
		
		// Format properly and return
		dns_host_trim(host, maxlen);
		snprintf(hostname, (size_t)maxlen + 1, "%s", host);
		return RETVAL_OK;
	} else {
		// If not, then we return the actual IP address. We also signal
		// that we could not look it up with RETVAL_NONAME.
		snprintf(hostname, (size_t)maxlen + 1, "%s", ip_address);

		// Also put it in the cache with ip address for host name
		if(db) {
			retval = dns_cache_add(db, ip_address, ip_address);
			if(retval)
				fprintf(stderr, "! Warning, failed to add new hostname to cache.\n");
		}

		// Not regarded as a fatal error, just a signal in RETVAL that we did not look up a name
		return RETVAL_NONAME; 
	}
}
