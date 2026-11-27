#include "Api.h"
#include "generated/owner.reflect.h"

static_assert(owner_reflected == FIXTURE_VALUE);

int reflectedValue()
{
    return owner_reflected;
}
