
#include "utils.h"

#include <libplacebo/cache.h>

#ifdef PL_HAVE_WIN32
#include <direct.h>
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

// Returns "foo" for even keys, "bar" for odd
static pl_cache_obj lookup_foobar(void *priv, uint64_t key)
{
    return (pl_cache_obj){
        .key = 0xFFFF, // test key sanity
        .data = (key & 1) ? "bar" : "foo",
        .size = 3,
    };
}

static void update_count(void *priv, pl_cache_obj obj)
{
    int *count = priv;
    *count += obj.size ? 1 : -1;
}

struct mem_io
{
    uint8_t *data;
    size_t size;
    size_t cap;
    size_t pos;
};

static void mem_write(void *priv, size_t size, const void *ptr)
{
    struct mem_io *io = priv;
    if (io->size + size > io->cap)
    {
        size_t cap = io->cap ? io->cap : 64;
        while (cap < io->size + size)
        {
            cap *= 2;
        }
        uint8_t *data = realloc(io->data, cap);
        REQUIRE(data);
        io->data = data;
        io->cap = cap;
    }
    memcpy(io->data + io->size, ptr, size);
    io->size += size;
}

static bool mem_read(void *priv, size_t size, void *ptr)
{
    struct mem_io *io = priv;
    if (io->pos + size > io->size)
    {
        return false;
    }
    memcpy(ptr, io->data + io->pos, size);
    io->pos += size;
    return true;
}

static void count_objects(void *priv, pl_cache_obj obj)
{
    int *count = priv;
    REQUIRE(obj.key);
    REQUIRE(obj.size);
    *count += 1;
}

static bool make_temp_dir(char *dir, size_t dir_size)
{
#ifdef PL_HAVE_WIN32
    char tmp[MAX_PATH];
    if (!GetTempPathA(sizeof(tmp), tmp))
    {
        return false;
    }
    snprintf(dir, dir_size, "%spl_cache_%lu\\", tmp, (unsigned long)GetCurrentProcessId());
    if ((_mkdir(dir) != 0) && (GetFileAttributesA(dir) == INVALID_FILE_ATTRIBUTES))
    {
        return false;
    }
    return true;
#else
    const char *tmp = getenv("TMPDIR");
    if (!tmp || !tmp[0])
    {
        tmp = "/tmp";
    }
    snprintf(dir, dir_size, "%s/pl_cache_%d/", tmp, (int)getpid());
    if ((mkdir(dir, 0700) != 0) && (access(dir, F_OK) != 0))
    {
        return false;
    }
    return true;
#endif
}

static void remove_cache_file(const char *dir, uint64_t key)
{
    char path[512];
    snprintf(path, sizeof(path), "%s%016" PRIx64, dir, key);
    remove(path);
}

#define KEY1 UINT64_C(0x9c65575f419288f5)
#define KEY2 UINT64_C(0x92da969be9b88086)
#define KEY3 UINT64_C(0x7fcb62540b00bc8b)
#define KEY4 UINT64_C(0x46c60ec11af9dde3)
#define KEY5 UINT64_C(0xcb6760b98ece2477)
#define KEY6 UINT64_C(0xf37dc72b7f9e5c88)
#define KEY7 UINT64_C(0x30c18c962d82e5f5)

int main()
{
    pl_log log = pl_test_logger();
    pl_cache test = pl_cache_create(pl_cache_params(.log = log, .max_object_size = 16, .max_total_size = 32, ));

    pl_cache_obj obj1 = {.key = KEY1, .data = "abc", .size = 3};
    pl_cache_obj obj2 = {.key = KEY2, .data = "de", .size = 2};
    pl_cache_obj obj3 = {.key = KEY3, .data = "xyzw", .size = 4};
    REQUIRE_CMP(pl_cache_signature(test), ==, 0x0, PRIu64);

    REQUIRE(pl_cache_try_set(test, &obj1));
    REQUIRE_CMP(pl_cache_signature(test), ==, KEY1, PRIu64);
    REQUIRE(pl_cache_try_set(test, &obj2));
    REQUIRE_CMP(pl_cache_signature(test), ==, KEY1 ^ KEY2, PRIu64);
    REQUIRE(pl_cache_try_set(test, &obj3));
    REQUIRE_CMP(pl_cache_signature(test), ==, KEY1 ^ KEY2 ^ KEY3, PRIu64);
    REQUIRE_CMP(pl_cache_size(test), ==, 9, "zu");
    REQUIRE_CMP(pl_cache_objects(test), ==, 3, "d");
    REQUIRE(pl_cache_try_set(test, &obj2)); // delete KEY2
    REQUIRE_CMP(pl_cache_size(test), ==, 7, "zu");
    REQUIRE_CMP(pl_cache_objects(test), ==, 2, "d");
    REQUIRE_CMP(pl_cache_signature(test), ==, KEY1 ^ KEY3, PRIu64);

    REQUIRE(pl_cache_get(test, &obj1));
    REQUIRE(!pl_cache_get(test, &obj2));
    REQUIRE(pl_cache_get(test, &obj3));
    REQUIRE_CMP(pl_cache_size(test), ==, 0, "zu");
    REQUIRE_CMP(pl_cache_objects(test), ==, 0, "d");
    REQUIRE_MEMEQ(obj1.data, "abc", 3);
    REQUIRE_MEMEQ(obj3.data, "xyzw", 4);

    // Re-insert removed objects (in reversed order)
    REQUIRE(pl_cache_try_set(test, &obj3));
    REQUIRE(pl_cache_try_set(test, &obj1));
    REQUIRE_CMP(pl_cache_size(test), ==, 7, "zu");
    REQUIRE_CMP(pl_cache_objects(test), ==, 2, "d");

    uint8_t ref[72];
    memset(ref, 0xbe, sizeof(ref));
    uint8_t *refp = ref;

#define PAD_ALIGN(x) PL_ALIGN2(x, sizeof(uint32_t))
#define W(type, ...)                                    \
    do                                                  \
    {                                                   \
        size_t sz = sizeof((type){__VA_ARGS__});        \
        pl_assert(ref + sizeof(ref) - refp >= sz);      \
        memcpy(refp, &(type){__VA_ARGS__}, sz);         \
        refp += sz;                                     \
        size_t pad_sz = PAD_ALIGN(sz) - sz;             \
        pl_assert(ref + sizeof(ref) - refp >= pad_sz);  \
        memcpy(refp, &(char[PAD_ALIGN(1)]){0}, pad_sz); \
        refp += pad_sz;                                 \
    } while (0)

    W(char[], 'p', 'l', '_', 'c', 'a', 'c', 'h', 'e'); // cache magic
    W(uint32_t, 1);                                    // cache version
    W(uint32_t, 2);                                    // number of objects

    // object 3
    W(uint64_t, KEY3); // key
    W(uint64_t, 4);    // size
#ifdef PL_HAVE_XXHASH
    W(uint64_t, 0xd43612ef3fbee8be); // hash
#else
    W(uint64_t, 0xec18884e5e471117); // hash
#endif
    W(char[], 'x', 'y', 'z', 'w'); // data

    // object 1
    W(uint64_t, KEY1); // key
    W(uint64_t, 3);    // size
#ifdef PL_HAVE_XXHASH
    W(uint64_t, 0x78af5f94892f3950); // hash
#else
    W(uint64_t, 0x3a204d408a2e2d77); // hash
#endif
    W(char[], 'a', 'b', 'c'); // data

#undef W
#undef PAD_ALIGN

    uint8_t data[100];
    pl_static_assert(sizeof(data) >= sizeof(ref));
    REQUIRE_CMP(pl_cache_save(test, data, sizeof(data)), ==, sizeof(ref), "zu");
    REQUIRE_MEMEQ(data, ref, sizeof(ref));

    pl_cache test2 = pl_cache_create(pl_cache_params(.log = log));
    REQUIRE_CMP(pl_cache_load(test2, data, sizeof(data)), ==, 2, "d");
    REQUIRE_CMP(pl_cache_signature(test), ==, pl_cache_signature(test2), PRIu64);
    REQUIRE_CMP(pl_cache_size(test2), ==, 7, "zu");
    REQUIRE_CMP(pl_cache_save(test2, NULL, 0), ==, sizeof(ref), "zu");
    REQUIRE_CMP(pl_cache_save(test2, data, sizeof(data)), ==, sizeof(ref), "zu");
    REQUIRE_MEMEQ(data, ref, sizeof(ref));

    // Test loading invalid data
    REQUIRE_CMP(pl_cache_load(test2, ref, 0), <, 0, "d");             // empty file
    REQUIRE_CMP(pl_cache_load(test2, ref, 5), <, 0, "d");             // truncated header
    REQUIRE_CMP(pl_cache_load(test2, ref, 64), ==, 1, "d");           // truncated object data
    data[sizeof(ref) - 2] = 'X';                                      // corrupt data
    REQUIRE_CMP(pl_cache_load(test2, data, sizeof(ref)), ==, 1, "d"); // bad checksum
    pl_cache_destroy(&test2);

    // Inserting too large object should fail
    uint8_t zero[32] = {0};
    pl_cache_obj obj4 = {.key = KEY4, .data = zero, .size = 32};
    REQUIRE(!pl_cache_try_set(test, &obj4));
    REQUIRE(!pl_cache_get(test, &obj4));
    REQUIRE_CMP(pl_cache_size(test), ==, 7, "zu");
    REQUIRE_CMP(pl_cache_objects(test), ==, 2, "d");

    // Inserting 16-byte object should succeed, and not purge old entries
    obj4 = (pl_cache_obj){.key = KEY4, .data = zero, .size = 16};
    REQUIRE(pl_cache_try_set(test, &obj4));
    REQUIRE_CMP(pl_cache_size(test), ==, 23, "zu");
    REQUIRE_CMP(pl_cache_objects(test), ==, 3, "d");
    REQUIRE(pl_cache_get(test, &obj1));
    REQUIRE(pl_cache_get(test, &obj3));
    REQUIRE(pl_cache_get(test, &obj4));
    pl_cache_set(test, &obj1);
    pl_cache_set(test, &obj3);
    pl_cache_set(test, &obj4);
    REQUIRE_CMP(pl_cache_size(test), ==, 23, "zu");
    REQUIRE_CMP(pl_cache_objects(test), ==, 3, "d");

    // Inserting another 10-byte object should purge entry KEY1
    pl_cache_obj obj5 = {.key = KEY5, .data = zero, .size = 10};
    REQUIRE(pl_cache_try_set(test, &obj5));
    REQUIRE_CMP(pl_cache_size(test), ==, 30, "zu");
    REQUIRE_CMP(pl_cache_objects(test), ==, 3, "d");
    REQUIRE(!pl_cache_get(test, &obj1));
    REQUIRE(pl_cache_get(test, &obj3));
    REQUIRE(pl_cache_get(test, &obj4));
    REQUIRE(pl_cache_get(test, &obj5));
    pl_cache_set(test, &obj3);
    pl_cache_set(test, &obj4);
    pl_cache_set(test, &obj5);
    REQUIRE_CMP(pl_cache_size(test), ==, 30, "zu");
    REQUIRE_CMP(pl_cache_objects(test), ==, 3, "d");

    // Inserting final 6-byte object should purge entry KEY3
    pl_cache_obj obj6 = {.key = KEY6, .data = zero, .size = 6};
    REQUIRE(pl_cache_try_set(test, &obj6));
    REQUIRE_CMP(pl_cache_size(test), ==, 32, "zu");
    REQUIRE_CMP(pl_cache_objects(test), ==, 3, "d");
    REQUIRE(!pl_cache_get(test, &obj3));
    REQUIRE(pl_cache_get(test, &obj4));
    REQUIRE(pl_cache_get(test, &obj5));
    REQUIRE(pl_cache_get(test, &obj6));
    REQUIRE_CMP(pl_cache_size(test), ==, 0, "zu");
    REQUIRE_CMP(pl_cache_objects(test), ==, 0, "d");
    pl_cache_obj_free(&obj4);
    pl_cache_obj_free(&obj5);
    pl_cache_obj_free(&obj6);

    // Test callback API
    int num_objects = 0;
    test2 = pl_cache_create(pl_cache_params(.get = lookup_foobar, .set = update_count, .priv = &num_objects, ));

    REQUIRE(pl_cache_get(test2, &obj1));
    REQUIRE_CMP(obj1.key, ==, KEY1, PRIu64);
    REQUIRE_CMP(obj1.size, ==, 3, "zu");
    REQUIRE_MEMEQ(obj1.data, "bar", 3);
    REQUIRE(pl_cache_get(test2, &obj2));
    REQUIRE_CMP(obj2.key, ==, KEY2, PRIu64);
    REQUIRE_CMP(obj2.size, ==, 3, "zu");
    REQUIRE_MEMEQ(obj2.data, "foo", 3);
    REQUIRE_CMP(pl_cache_objects(test2), ==, 0, "d");
    REQUIRE_CMP(num_objects, ==, 0, "d");
    REQUIRE(pl_cache_try_set(test2, &obj1));
    REQUIRE(pl_cache_try_set(test2, &obj2));
    REQUIRE(pl_cache_try_set(test2, &(pl_cache_obj){.key = KEY7, .data = "abcde", .size = 5}));
    REQUIRE_CMP(pl_cache_objects(test2), ==, 3, "d");
    REQUIRE_CMP(num_objects, ==, 3, "d");
    REQUIRE(pl_cache_try_set(test2, &obj1));
    REQUIRE(pl_cache_try_set(test2, &obj2));
    REQUIRE_CMP(pl_cache_objects(test2), ==, 1, "d");
    REQUIRE_CMP(num_objects, ==, 1, "d");
    pl_cache_destroy(&test2);

    // Reset, iterate, and the callback save/load path
    test2 = pl_cache_create(pl_cache_params(.log = log));
    REQUIRE(pl_cache_try_set(test2, &(pl_cache_obj){.key = KEY1, .data = "abc", .size = 3}));
    REQUIRE(pl_cache_try_set(test2, &(pl_cache_obj){.key = KEY3, .data = "xyzw", .size = 4}));
    int iterated = 0;
    pl_cache_iterate(test2, count_objects, &iterated);
    REQUIRE_CMP(iterated, ==, 2, "d");
    REQUIRE_CMP(pl_cache_objects(test2), ==, 2, "d");

    struct mem_io io = {0};
    REQUIRE_CMP(pl_cache_save_ex(test2, mem_write, &io), ==, 2, "d");
    REQUIRE_CMP(io.size, ==, pl_cache_save(test2, NULL, 0), "zu");
    pl_cache test3 = pl_cache_create(pl_cache_params(.log = log));
    REQUIRE_CMP(pl_cache_load_ex(test3, mem_read, &io), ==, 2, "d");
    REQUIRE_CMP(pl_cache_signature(test2), ==, pl_cache_signature(test3), PRIu64);
    REQUIRE_CMP(pl_cache_size(test3), ==, 7, "zu");

    FILE *fp = tmpfile();
    REQUIRE(fp);
    REQUIRE_CMP(pl_cache_save_file(test2, fp), ==, 2, "d");
    rewind(fp);
    pl_cache test4 = pl_cache_create(pl_cache_params(.log = log));
    REQUIRE_CMP(pl_cache_load_file(test4, fp), ==, 2, "d");
    REQUIRE_CMP(pl_cache_signature(test2), ==, pl_cache_signature(test4), PRIu64);
    fclose(fp);

    pl_cache_reset(test2);
    REQUIRE_CMP(pl_cache_objects(test2), ==, 0, "d");
    REQUIRE_CMP(pl_cache_size(test2), ==, 0, "zu");
    REQUIRE_CMP(pl_cache_signature(test2), ==, 0x0, PRIu64);
    REQUIRE(pl_cache_try_set(test2, &(pl_cache_obj){.key = KEY2, .data = "de", .size = 2}));
    REQUIRE_CMP(pl_cache_objects(test2), ==, 1, "d");

    char dir[512];
    if (make_temp_dir(dir, sizeof(dir)))
    {
        pl_cache_obj stored = {.key = KEY1, .data = "abc", .size = 3};
        pl_cache_set_dir(dir, stored);
        pl_cache_obj loaded = pl_cache_get_dir(dir, KEY1);
        REQUIRE_CMP(loaded.size, ==, 3, "zu");
        REQUIRE_MEMEQ(loaded.data, "abc", 3);
        pl_cache_obj_free(&loaded);

        // Existing files are left untouched
        stored = (pl_cache_obj){.key = KEY1, .data = "xyz", .size = 3};
        pl_cache_set_dir(dir, stored);
        loaded = pl_cache_get_dir(dir, KEY1);
        REQUIRE_CMP(loaded.size, ==, 3, "zu");
        REQUIRE_MEMEQ(loaded.data, "abc", 3);
        pl_cache_obj_free(&loaded);

        stored = (pl_cache_obj){.key = KEY1, .size = 0};
        pl_cache_set_dir(dir, stored);
        loaded = pl_cache_get_dir(dir, KEY1);
        REQUIRE_CMP(loaded.size, ==, 0, "zu");

        loaded = pl_cache_get_dir(dir, KEY7);
        REQUIRE_CMP(loaded.size, ==, 0, "zu");

        remove_cache_file(dir, KEY1);
#ifdef PL_HAVE_WIN32
        _rmdir(dir);
#else
        rmdir(dir);
#endif
    }

    free(io.data);
    pl_cache_destroy(&test4);
    pl_cache_destroy(&test3);
    pl_cache_destroy(&test2);

    pl_cache_destroy(&test);
    pl_log_destroy(&log);
    return 0;
}
