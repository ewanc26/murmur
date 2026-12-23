#include "util/user.h"

#include <nn/act.h>

extern "C" uint32_t
murmur_user_persistent_id(void)
{
   if (nn::act::Initialize().IsFailure()) {
      return 0;
   }
   const uint32_t id = nn::act::GetPersistentId();
   nn::act::Finalize();
   return id;
}
