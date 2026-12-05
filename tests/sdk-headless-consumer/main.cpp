#include "Model.hpp"
#include <cmath>
#include <type_traits>

int main()
{
    headless_fixture::ContactModel model;
    static_assert(std::is_same_v<decltype(model.Half(0.0f)), float>);
    static_assert(headless_fixture::ContactModel::Title == "\"caf\303\251\"");
    static_assert(headless_fixture::ContactModel::Empty.empty());
    if (model.Half(1.5f) != 0.75f)
        return 1;
    if (!std::signbit(model.Half(-0.0f)))
        return 2;
    if (model.ReadArgumentsName() != "\"arguments\"" || model.ReadTitle() != "\"caf\303\251\"")
        return 3;
    if (model.ReadPartId() != 7U)
        return 4;
    return 0;
}
