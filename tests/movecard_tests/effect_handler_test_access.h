#ifndef EFFECT_HANDLER_TEST_ACCESS_H
#define EFFECT_HANDLER_TEST_ACCESS_H

#include "game/effect_handler.h"

/// Adds and removes made-up handlers. Only tests can: the server's registry never changes once it is made, so its
/// games read it without a lock.
struct EffectHandlerTestAccess
{
    static void add(const std::shared_ptr<const EffectHandler> &handler)
    {
        registry().add(handler);
    }
    static void remove(const QString &family)
    {
        registry().remove(family);
    }

private:
    static EffectHandlerRegistry &registry()
    {
        return const_cast<EffectHandlerRegistry &>(EffectHandlerRegistry::instance());
    }
};

#endif
