#include <cassert>
#include <cstddef>
#include <cstdlib>
#include <cstring>

typedef int LETag;
typedef signed char jbyte;
typedef int jsize;
typedef void* jbyteArray;
#define JNIEXPORT
#define IS_NULL(p) ((p) == NULL)

#include "font_cache_types.inc"
static const LETag cacheMap[LAYOUTCACHE_ENTRIES] = {1, 2, 3, 4, 5, 6};
static struct { int getTableBytesMID; } sunFontIDs;

struct JNIEnv {
  bool pending = false, fail_call = false, fail_read = false, missing = false;
  int calls = 0, length = 3;
  void* CallObjectMethod(void*, int, LETag) {
    ++calls;
    pending = fail_call;
    return (missing || pending) ? NULL : this;
  }
  bool ExceptionCheck() { return pending; }
  int GetArrayLength(void*) { return length; }
  void GetByteArrayRegion(void*, int, int n, jbyte* out) {
    if (fail_read) pending = true;
    else memset(out, 42, n);
  }
};
static void JNU_ThrowOutOfMemoryError(JNIEnv* env, const char*) { env->pending = true; }
class FontInstanceAdapter {
public:
  JNIEnv* env;
  void* font2D;
  TTLayoutTableCache* layoutTables;
  const void* getFontTable(LETag tag, size_t& length) const;
};
static bool fail_allocation;
static void* test_malloc(size_t size) { return fail_allocation ? NULL : malloc(size); }
#define malloc test_malloc
#include "font_cache_adapter.inc"
#undef malloc
#include "font_cache_free.inc"

static TTLayoutTableCache* cache() {
  TTLayoutTableCache* c = (TTLayoutTableCache*)calloc(1, sizeof(*c));
  for (int i = 0; i < LAYOUTCACHE_ENTRIES; ++i) c->entries[i].len = -1;
  return c;
}
int main() {
  JNIEnv env;
  FontInstanceAdapter adapter = {&env, NULL, cache()};
  size_t len;
  const void* data = adapter.getFontTable(1, len);
  assert(data && len == 3 && ((const jbyte*)data)[0] == 42);
  assert(adapter.getFontTable(1, len) == data && env.calls == 1);
  env.length = 0;
  assert(adapter.getFontTable(2, len) && len == 0);
  env.length = 3;
  fail_allocation = true;
  assert(!adapter.getFontTable(3, len) && env.pending && adapter.layoutTables->entries[2].len == -1);
  fail_allocation = false;
  env.pending = false;
  env.fail_read = true;
  assert(!adapter.getFontTable(3, len) && env.pending && adapter.layoutTables->entries[2].len == -1);
  env.pending = false;
  env.fail_read = false;
  env.fail_call = true;
  assert(!adapter.getFontTable(3, len) && env.pending && adapter.layoutTables->entries[2].len == -1);
  env.pending = false;
  env.fail_call = false;
  assert(adapter.getFontTable(3, len) && len == 3);
  env.missing = true;
  assert(!adapter.getFontTable(4, len) && !env.pending && adapter.layoutTables->entries[3].len == 0);
  freeLayoutTableCache(adapter.layoutTables);
}
