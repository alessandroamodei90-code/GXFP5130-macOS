/* chiedi <regola>: chiede a macOS una sola autorizzazione e controlla che la password non torni al
 * programma richiedente. Uscita: 0 concessa, 1 negata, 2 errore, 3 PASSWORD ESPOSTA. Non stampa mai segreti. */
#include <Security/Authorization.h>
#include <Security/AuthorizationTags.h>
#include <stdio.h>
#include <string.h>
int main(int c, char **v)
{
	AuthorizationRef a = NULL;
	AuthorizationItem i = { c == 2 ? v[1] : "", 0, NULL, 0 };
	AuthorizationRights r = { 1, &i };
	AuthorizationItemSet *info = NULL;
	OSStatus s;
	int leak = 0;

	if (c != 2 || AuthorizationCreate(NULL, kAuthorizationEmptyEnvironment, kAuthorizationFlagDefaults, &a))
		return 2;
	s = AuthorizationCopyRights(a, &r, kAuthorizationEmptyEnvironment, kAuthorizationFlagExtendRights |
				    kAuthorizationFlagInteractionAllowed, NULL);
	if (s == errAuthorizationSuccess && AuthorizationCopyInfo(a, NULL, &info) == errAuthorizationSuccess && info) {
		for (UInt32 k = 0; k < info->count; k++)
			if (!strcmp(info->items[k].name, kAuthorizationEnvironmentPassword) && info->items[k].valueLength)
				leak = 1;
		AuthorizationFreeItemSet(info);
	}
	AuthorizationFree(a, kAuthorizationFlagDestroyRights);
	if (leak) { puts("PASSWORD ESPOSTA al programma richiedente"); return 3; }
	if (s == errAuthorizationSuccess) return 0;
	if (s == errAuthorizationDenied || s == errAuthorizationCanceled || s == errAuthorizationInteractionNotAllowed) return 1;
	printf("errore %d\n", (int)s);
	return 2;
}
