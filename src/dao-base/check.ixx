module;

#include "absl/log/absl_check.h"

export module dao.base:check;

export {

#define BT_CHECK(condition) ABSL_CHECK(condition)
#define BT_CHECK_EQ(condition_1, condition_2) \
  ABSL_CHECK_EQ(condition_1, condition_2)
#define BT_CHECK_NE(condition_1, condition_2) \
  ABSL_CHECK_NE(condition_1, condition_2)

#ifdef DEBUG

#define BT_DCHECK(condition) ABSL_DCHECK(condition)
#define BT_DCHECK_EQ(condition_1, condition_2) \
  ABSL_DCHECK_EQ(condition_1, condition_2)
#define BT_DCHECK_NE(condition_1, condition_2) \
  ABSL_DCHECK_NE(condition_1, condition_2)

#else

#define BT_DCHECK(condition) ((void)0);
#define BT_DCHECK_EQ(condition_1, condition_2) ((void)0);
#define BT_DCHECK_NE(condition_1, condition_2) ((void)0);

#endif

}
