/* SPDX-License-Identifier: GPL-2.0-only WITH Classpath-exception-2.0 */
#include <ctype.h>
#include <sys/system_properties.h>

/* Bionic's C.UTF-8 locale carries the codeset but not the device's language.
 * Android stores its default locale as a BCP 47 tag. This storage has the
 * same lifetime as the java_props_t strings used during VM initialization. */
static int androidLocale(JNIEnv *env, char **language, char **script,
                         char **country, char **variant, char **encoding) {
    char property[PROP_VALUE_MAX];
    if (__system_property_get("persist.sys.locale", property) <= 0 &&
        __system_property_get("ro.product.locale", property) <= 0) {
        return 0;
    }

    char *tag = strdup(property);
    if (tag == NULL) {
        JNU_ThrowOutOfMemoryError(env, NULL);
        return 0;
    }
    char *next = tag;
    char *lang = strsep(&next, "-");
    if (!*lang) {
        free(tag);
        return 0;
    }
    *language = lang;
    if (encoding != NULL) *encoding = "UTF-8";

    if (next != NULL && strcspn(next, "-") == 4 && isalpha((unsigned char)*next)) {
        *script = strsep(&next, "-");
    }
    if (next != NULL && (strcspn(next, "-") == 2 ||
            (strcspn(next, "-") == 3 && isdigit((unsigned char)*next)))) {
        *country = strsep(&next, "-");
    }
    /* A singleton introduces an extension or private-use subtag. */
    char *first_variant = next;
    while (next != NULL && strcspn(next, "-") >= 4) {
        char *part = strsep(&next, "-");
        if (part == first_variant) {
            *variant = part;
        } else {
            part[-1] = '_';  /* join adjacent variant subtags */
        }
    }
    return 1;
}
