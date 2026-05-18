#pragma once

#include <cstdlib>
#include <iostream>

#include "base/config.h"

#define BT_CHECK(condition)                                            \
  do {                                                              \
    if (!(condition)) {                                             \
      std::cerr << "Debug assertion failed: " << #condition         \
                << "\nFile: " << __FILE__ << "\nLine: " << __LINE__ \
                << std::endl;                                       \
      std::abort();                                                 \
    }                                                               \
  } while (false);

#define BT_CHECK_EQ(condition_1, condition_2)                                              \
  do {                                                                                  \
    if (!((condition_1) == (condition_2)) {                                           \
      std::cerr << "Debug assertion failed: " << #condition_1 << "==" << #condition_2 \
                << "\nFile: " << __FILE__                 \
                << "\nLine: " << __LINE__ << std::endl;                               \
      std::abort();                                                                   \
    }                                                                                   \
  } while (false);

#define BT_CHECK_NE(condition_1, condition_2)                                              \
  do {                                                                                  \
    if (!((condition_1) != (condition_2)) {                                           \
      std::cerr << "Debug assertion failed: " << #condition_1 << "!=" << #condition_2 \
                << "\nFile: " << __FILE__                 \
                << "\nLine: " << __LINE__ << std::endl;                               \
      std::abort();                                                                   \
    }                                                                                   \
  } while (false);

#ifdef DEBUG

#define BT_DCHECK(condition)                                           \
  do {                                                              \
    if (!(condition)) {                                             \
      std::cerr << "Debug assertion failed: " << #condition         \
                << "\nFile: " << __FILE__ << "\nLine: " << __LINE__ \
                << std::endl;                                       \
      std::abort();                                                 \
    }                                                               \
  } while (0);

#define BT_DCHECK_EQ(condition_1, condition_2)                                             \
  do {                                                                                  \
    if (!((condition_1) == (condition_2)) {                                           \
      std::cerr << "Debug assertion failed: " << #condition_1 << "==" << #condition_2 \
                << "\nFile: " << __FILE__                 \
                << "\nLine: " << __LINE__ << std::endl;                               \
      std::abort();                                                                   \
    }                                                                                   \
  } while (0);

#define BT_DCHECK_NE(condition_1, condition_2)                                             \
  do {                                                                                  \
    if (!((condition_1) != (condition_2)) {                                           \
      std::cerr << "Debug assertion failed: " << #condition_1 << "!=" << #condition_2 \
                << "\nFile: " << __FILE__                 \
                << "\nLine: " << __LINE__ << std::endl;                               \
      std::abort();                                                                   \
    }                                                                                   \
  } while (0);

#else

#define BT_DCHECK(condition) ((void)0);
#define BT_DCHECK_EQ(condition_1, condition_2) ((void)0);
#define BT_DCHECK_NE(condition_1, condition_2) ((void)0);

#endif
