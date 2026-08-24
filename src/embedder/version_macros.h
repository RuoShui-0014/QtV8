#pragma once

#include <v8-version.h>

namespace embd {

// 判断 V8 版本是否 >= (major, minor, build)
#define V8_AT_LEAST(major, minor, build)                          \
  (V8_MAJOR_VERSION > (major) ||                                  \
   (V8_MAJOR_VERSION == (major) && V8_MINOR_VERSION > (minor)) || \
   (V8_MAJOR_VERSION == (major) && V8_MINOR_VERSION == (minor) && \
    V8_BUILD_NUMBER >= (build)))

// 判断 V8 版本是否 <= (major, minor, build)
#define V8_AT_MOST(major, minor, build)                           \
  (V8_MAJOR_VERSION < (major) ||                                  \
   (V8_MAJOR_VERSION == (major) && V8_MINOR_VERSION < (minor)) || \
   (V8_MAJOR_VERSION == (major) && V8_MINOR_VERSION == (minor) && \
    V8_BUILD_NUMBER <= (build)))

// 判断 V8 版本是否 == (major, minor, build)
#define V8_IS_EXACTLY(major, minor, build)                       \
  (V8_MAJOR_VERSION == (major) && V8_MINOR_VERSION == (minor) && \
   V8_BUILD_NUMBER == (build))

// 判断 V8 版本是否在闭区间 [minMajor.minMinor.minBuild,
// maxMajor.maxMinor.maxBuild]
#define V8_IN_RANGE(minMajor, minMinor, minBuild, maxMajor, maxMinor, \
                    maxBuild)                                         \
  (V8_AT_LEAST(minMajor, minMinor, minBuild) &&                       \
   V8_AT_MOST(maxMajor, maxMinor, maxBuild))

// 判断 V8 版本是否在开区间 (minMajor.minMinor, maxMajor.maxMinor)，不比较 build
// 号
#define V8_BETWEEN(minMajor, minMinor, maxMajor, maxMinor) \
  (V8_AT_LEAST(minMajor, minMinor, 0) && V8_AT_MOST(maxMajor, maxMinor, 0))

}  // namespace embd
