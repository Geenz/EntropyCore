#include "generated/first.h"
#include "generated/second.h"

int main(void)
{
    first_SwigComparison* first = first_SwigComparison_new(7);
    second_SwigComparison* second = second_SwigComparison_new(11);
    if (!first || !second || first_SwigComparison_add_i(first, 3) != 10 ||
        second_SwigComparison_add_i(second, 3) != 14)
        return 1;
    first_SwigComparison_delete(first);
    second_SwigComparison_delete(second);
    return 0;
}
