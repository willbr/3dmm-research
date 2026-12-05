/* Licensed under the MIT License. */
#ifndef KAUAI_TEXT_DRAW_CALLBACK_H
#define KAUAI_TEXT_DRAW_CALLBACK_H

#include <exception>

namespace KauaiFonts
{
template <class Operation>
int TextDrawCallback(std::exception_ptr &error, Operation operation)
{
    try
    {
        return operation();
    }
    catch (...)
    {
        error = std::current_exception();
        return 0;
    }
}
} // namespace KauaiFonts

#endif
