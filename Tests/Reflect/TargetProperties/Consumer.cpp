#include "Api.h"
#include "generated/owner.reflect.h"

static_assert(owner_reflected == FIXTURE_VALUE);

int main()
{
    return reflectedValue() == owner_reflected ? 0 : 1;
}
