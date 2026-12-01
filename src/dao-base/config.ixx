export module dao.base:config;

export {

#if defined(OS_WIN)

#if defined(BUILDING_SHARED)
#define BASE_EXPORT __declspec(dllexport)
#elif defined(USING_SHARED)
#define BASE_EXPORT __declspec(dllimport)
#else
#define BASE_EXPORT
#endif

#else

#define BASE_EXPORT __attribute__((visibility("default")))

#endif

#if !defined(DEBUG) && (defined(_DEBUG) || defined(DEBUG_) || defined(_DEBUG_))
#define DEBUG
#endif

#if defined(DEBUG)
#define _DCODE_ 1
#else
#define _DCODE_ 0
#endif

#define DCODE(x)             \
  do {                       \
    if constexpr (_DCODE_) { \
      x                      \
    }                        \
  } while (0);

#define CODE(x, y)           \
  do {                       \
    if constexpr (_DCODE_) { \
      x                      \
    } else {                 \
      y                      \
    }                        \
  } while (0);

}