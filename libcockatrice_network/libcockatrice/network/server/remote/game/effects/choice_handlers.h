#ifndef SERVER_EFFECTS_CHOICE_HANDLERS_H
#define SERVER_EFFECTS_CHOICE_HANDLERS_H

#include <memory>

class EffectHandler;

namespace effecthandlers
{
/// effects/peek_reveal_handler.cpp: PeekAndReveal.
std::shared_ptr<const EffectHandler> makePeekRevealHandler();
/// effects/reveal_look_handler.cpp: RearrangeTopOfLibrary and RevealHand.
std::shared_ptr<const EffectHandler> makeRevealLookHandler();
} // namespace effecthandlers

#endif
