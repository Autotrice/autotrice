/** @file t8_158_rest_of_effect_options_5_small_new_test.cpp
 *  @brief Effect options, small state pieces: Charm's `ChoiceRestriction$ YourLastCombat` (the modes chosen in the
 *         caster's last combat are barred, the current combat's are not) and `Stackable$ False` on an Effect that
 *         remembers objects (the duplicate test compares the remembered sets). Made-up SVars.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"echo", "Name:Test Echo\nManaCost:1 B\nTypes:Enchantment\n"
             "A:AB$ Charm | Cost$ 0 | Choices$ DBDraw,DBGain,DBHurt | ChoiceRestriction$ YourLastCombat\n"
             "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ 4 | SpellDescription$ Gain 4 life.\n"
             "SVar:DBHurt:DB$ LoseLife | LifeAmount$ 1 | SpellDescription$ Lose 1 life.\n"},
    {"memory", "Name:Test Memory\nManaCost:1 U\nTypes:Instant\n"
               "A:SP$ Effect | StaticAbilities$ Anthem | RememberObjects$ Valid Creature.YouCtrl | Stackable$ False\n"
               "SVar:Anthem:Mode$ Continuous | Affected$ Creature.IsRemembered | AddPower$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Echo", "main");
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Memory", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class EffectOptionsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            Server_CardZone *fromZone = player->getZones().value(from);
            Server_CardZone *toZone = player->getZones().value(to);
            const QList<Server_Card *> cards = fromZone->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = toZone->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, fromZone, {&move}, toZone, 0, 0), Response::RespOk);
                for (Server_Card *moved : toZone->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Activates ability @p index of @p card; the ability token is the new top of the caster's stack.
    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::STACK)->getCards().last();
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    /// Resolves the top of @p player's stack and returns the first prompt it asks.
    Event_PromptRequest resolveToPrompt(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        EXPECT_EQ(resolve(player, card, ges), Response::RespOk) << refusalOf(ges).toStdString();
        const Event_PromptRequest ask = requestOf(ges);
        EXPECT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
        return ask;
    }
};

TEST_F(EffectOptionsTest, YourLastCombatIsAcceptedAndUnknownRestrictionsAreNot)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars{{"DBA", "DB$ GainLife | LifeAmount$ 1"}};
    const auto check = [&](const char *restriction) {
        return checkAbilityLink(
            ScriptAbility::parse(QString("SP$ Charm | Choices$ DBA | ChoiceRestriction$ %1").arg(restriction)), false,
            &svars);
    };
    EXPECT_TRUE(check("YourLastCombat").isEmpty()) << check("YourLastCombat").join(",").toStdString();
    EXPECT_TRUE(check("ThisGame").isEmpty());
    EXPECT_TRUE(check("ThisTurn").isEmpty());
    EXPECT_TRUE(check("Forever").contains("param:Charm.ChoiceRestriction"));
}

TEST_F(EffectOptionsTest, YourLastCombatBarsThePreviousCombatsModes)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *echo = put(p, "Test Echo", ZoneNames::TABLE);
    ASSERT_NE(echo, nullptr);
    game->setActivePhase(4); // the first combat begins
    ASSERT_EQ(game->getTurnHistory()->combatsBegun, 1);

    // First combat: every mode is offered; pick Draw.
    Server_Card *first = activate(p, echo, 0);
    GameEventStorage ges;
    Event_PromptRequest ask = resolveToPrompt(p, first, ges);
    ASSERT_EQ(ask.prompt().options_size(), 3);
    GameEventStorage g2;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, g2), Response::RespOk);
    ASSERT_EQ(echo->getCharmPicks().size(), 1);
    EXPECT_EQ(echo->getCharmPicks().first().modes, QStringList{"DBDraw"});
    EXPECT_EQ(echo->getCharmPicks().first().combat, 1);

    // Same combat again: the pick was not made during the *last* combat, so Draw is still offered.
    Server_Card *second = activate(p, echo, 0);
    GameEventStorage ges2;
    ask = resolveToPrompt(p, second, ges2);
    EXPECT_EQ(ask.prompt().options_size(), 3);
    GameEventStorage g3;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {1}, g3), Response::RespOk);

    // A second combat in the same turn: both modes picked in the first one are barred.
    game->setActivePhase(9);
    game->setActivePhase(4);
    ASSERT_EQ(game->getTurnHistory()->combatsBegun, 2);
    Server_Card *third = activate(p, echo, 0);
    GameEventStorage ges3;
    ask = resolveToPrompt(p, third, ges3);
    EXPECT_EQ(ask.prompt().options_size(), 1);
    EXPECT_EQ(QString::fromStdString(ask.prompt().options(0).label()), "Lose 1 life.");
}

TEST_F(EffectOptionsTest, YourLastCombatBarsTheLastCombatAcrossTurnsAndOnlyForItsPlayer)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *echo = put(p, "Test Echo", ZoneNames::TABLE);
    ASSERT_NE(echo, nullptr);
    game->setActivePlayer(p->getPlayerId());
    game->setActivePhase(4);
    CardRulesState::CharmPick pick;
    pick.ability = "DBDraw,DBGain,DBHurt";
    pick.epoch = game->getTurnEpoch();
    pick.combat = 1;
    pick.playerId = p->getPlayerId();
    pick.modes = {"DBDraw"};
    echo->charmPicks().append(pick);
    game->nextTurn(true);
    game->nextTurn(true);
    ASSERT_EQ(game->getActivePlayer(), p->getPlayerId());
    ASSERT_NE(game->getTurnEpoch(), pick.epoch);
    game->setActivePhase(4); // a combat in a later turn
    const rules::ScriptAbility charm =
        rules::ScriptAbility::parse("DB$ Charm | Choices$ DBDraw,DBGain,DBHurt | ChoiceRestriction$ YourLastCombat");
    EXPECT_TRUE(effecthandlers::charmModeBarred(echo, game, p->getPlayerId(), charm, "DBDraw"));
    EXPECT_FALSE(effecthandlers::charmModeBarred(echo, game, p->getPlayerId(), charm, "DBGain"));
    // Another player's combat memory is not "yours".
    EXPECT_FALSE(effecthandlers::charmModeBarred(echo, game, players[1]->getPlayerId(), charm, "DBDraw"));
}

TEST_F(EffectOptionsTest, YourLastCombatIsTheLastCombatEvenWhenNothingWasPickedInIt)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePlayer(p->getPlayerId());
    Server_Card *echo = put(p, "Test Echo", ZoneNames::TABLE);
    ASSERT_NE(echo, nullptr);
    const rules::ScriptAbility charm =
        rules::ScriptAbility::parse("DB$ Charm | Choices$ DBDraw,DBGain,DBHurt | ChoiceRestriction$ YourLastCombat");
    const auto barred = [&](const char *mode) {
        return effecthandlers::charmModeBarred(echo, game, p->getPlayerId(), charm, mode);
    };
    game->setActivePhase(4);
    CardRulesState::CharmPick pick;
    pick.ability = "DBDraw,DBGain,DBHurt";
    pick.epoch = game->getTurnEpoch();
    pick.combat = 1;
    pick.playerId = p->getPlayerId();
    pick.modes = {"DBDraw"};
    echo->charmPicks().append(pick);

    // After that combat, in the same turn's second main phase, it is the last combat: Draw is barred.
    game->setActivePhase(9);
    EXPECT_TRUE(barred("DBDraw"));
    EXPECT_FALSE(barred("DBGain"));

    // The next combat: the pick was made in its previous combat, so Draw is barred.
    game->setActivePhase(4);
    ASSERT_EQ(game->getTurnHistory()->combatsBegun, 2);
    EXPECT_TRUE(barred("DBDraw"));

    // The combat after that: nothing was picked in combat 2, so every mode is offered again.
    game->setActivePhase(9);
    game->setActivePhase(4);
    ASSERT_EQ(game->getTurnHistory()->combatsBegun, 3);
    EXPECT_FALSE(barred("DBDraw"));
    EXPECT_FALSE(barred("DBGain"));
    EXPECT_FALSE(barred("DBHurt"));
}

TEST_F(EffectOptionsTest, StackableFalseKeepsEffectsThatRememberDifferentCards)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bearA = put(p, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bearA, nullptr);
    Server_Card *first = put(p, "Test Memory", ZoneNames::STACK);
    ASSERT_NE(first, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, first, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(game->getEffectStatics().first().remembered.size(), 1);
    EXPECT_EQ(game->getEffectStatics().first().remembered.first().cardId, bearA->getId());

    // A second bear: the same script now remembers two cards, so it is not the same effect.
    Server_Card *bearB = put(p, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bearB, nullptr);
    Server_Card *second = put(p, "Test Memory", ZoneNames::STACK);
    ASSERT_NE(second, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(p, second, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    ASSERT_EQ(game->getEffectStatics().size(), 2);
    EXPECT_EQ(game->getEffectStatics().last().remembered.size(), 2);

    // The same remembered set again is the same effect: Stackable$ False keeps one.
    Server_Card *third = put(p, "Test Memory", ZoneNames::STACK);
    ASSERT_NE(third, nullptr);
    GameEventStorage ges3;
    ASSERT_EQ(resolve(p, third, ges3), Response::RespOk) << refusalOf(ges3).toStdString();
    EXPECT_EQ(game->getEffectStatics().size(), 2);
    // Undo takes the deduplicated resolve back: it added nothing, so both effects stay.
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 2);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 1);
}

} // namespace
