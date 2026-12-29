/** @file t8_150_key_sharedrestrictions_param_across_4_effects_test.cpp
 *  @brief SharedKeywordsZone$ + SharedRestrictions$ on Pump / PumpAll: only the keywords some matching card in the
 * zones has are given. Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"flyer", "Name:Test Flyer\nManaCost:1 W\nTypes:Creature Bird\nPT:1/1\nK:Flying\n"},
    {"effort", "Name:Test Effort\nManaCost:2 W\nTypes:Sorcery\n"
               "A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | KW$ Flying & Trample & Protection | "
               "SharedKeywordsZone$ Battlefield | SharedRestrictions$ Creature.YouCtrl\n"},
    {"bleed", "Name:Test Bleed\nManaCost:2 W\nTypes:Sorcery\n"
              "A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | KW$ Flying & Trample | "
              "SharedKeywordsZone$ Graveyard | SharedRestrictions$ Creature.YouCtrl\n"},
    {"marshal", "Name:Test Marshal\nManaCost:3 W\nTypes:Creature Human\nPT:3/3\n"
                "A:AB$ Pump | Cost$ 0 | Defined$ Self | KW$ Flying & Trample | SharedKeywordsZone$ Battlefield | "
                "SharedRestrictions$ Creature.YouCtrl\n"},
    // The real card scripts (forge cardsfolder), verbatim apart from the Oracle line.
    {"myriarch",
     "Name:Majestic Myriarch\nManaCost:4 G\nTypes:Creature Chimera\nPT:*/*\n"
     "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X | Description$ x\n"
     "T:Mode$ Phase | Phase$ BeginCombat | TriggerZones$ Battlefield | Execute$ TrigPump | "
     "TriggerDescription$ At the beginning of each combat, CARDNAME gains flying until end of turn if you "
     "control a creature with flying.\n"
     "SVar:TrigPump:DB$ Pump | Defined$ Self | KW$ First Strike & Flying & Deathtouch & Double Strike & Haste & "
     "Hexproof & Indestructible & Lifelink & Menace & Reach & Trample & Vigilance | SharedKeywordsZone$ Battlefield | "
     "SharedRestrictions$ Creature.YouCtrl\n"
     "SVar:X:Count$Valid Creature.YouCtrl/Twice\n"},
    {"dryad", "Name:Sproutwatch Dryad\nManaCost:1 G G\nTypes:Creature Dryad\nPT:2/3\n"
              "T:Mode$ Phase | Phase$ BeginCombat | TriggerZones$ Battlefield | Execute$ TrigPump | "
              "TriggerDescription$ At the beginning of each combat, CARDNAME gains flying until end of turn if a "
              "creature you control or a card in your hand has flying.\n"
              "SVar:TrigPump:DB$ PumpAll | ValidCards$ Card.Self | KW$ First Strike & Flying & Deathtouch & Double "
              "Strike & Haste & Hexproof & Indestructible & Lifelink & Menace & Reach & Trample & Vigilance | "
              "SharedKeywordsZone$ Hand,Battlefield | SharedRestrictions$ Creature.YouCtrl\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Flyer", "Test Flyer", "Test Effort", "Test Bleed",
                             "Test Marshal", "Majestic Myriarch", "Sproutwatch Dryad"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SharedKeywordPumpTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};
    bool realCards = false;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        GameEventStorage ges;
        EXPECT_EQ(send(player, command, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Finds the first card called @p name in the hand, drawing it from the library when it is not there.
    Server_Card *fetch(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return inHand;
    }

    /// Takes the first card called @p name from hand or library to @p to.
    Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_Card *card = fetch(player, name);
        return card ? move(player, card, to) : nullptr;
    }

    /// Moves to @p newPhase (4 is the beginning of combat) and resolves the player's offered triggers.
    void goToPhaseAndResolveOffers(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        GameEventStorage phaseGes;
        ASSERT_EQ(send(player, command, phaseGes), Response::RespOk);
        QList<Server_Card *> offered;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offered.append(card);
            }
        }
        for (Server_Card *token : offered) {
            Command_ResolveCard resolve;
            resolve.set_card_id(token->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->cmdResolveCard(resolve, rc, ges), Response::RespOk);
        }
    }

    /// Casts @p spell for @p caster: onto the stack, an arrow to @p target (if any), then Command_ResolveCard.
    Response::ResponseCode cast(Server_Player *caster,
                                const QString &spell,
                                Server_Card *target,
                                GameEventStorage &ges,
                                Server_Card **spellOut = nullptr)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        if (spellOut) {
            *spellOut = onStack;
        }
        if (!onStack) {
            return Response::RespInternalError;
        }
        if (target) {
            Command_CreateArrow arrowCmd;
            arrowCmd.set_start_player_id(caster->getPlayerId());
            arrowCmd.set_start_zone(ZoneNames::STACK);
            arrowCmd.set_start_card_id(onStack->getId());
            arrowCmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrowCmd.set_target_zone(ZoneNames::TABLE);
            arrowCmd.set_target_card_id(target->getId());
            GameEventStorage arrowGes;
            EXPECT_EQ(caster->cmdCreateArrow(arrowCmd, rc, arrowGes), Response::RespOk);
        }
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(onStack->getId());
        return send(caster, command, ges);
    }

    Response::ResponseCode undo(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command, ges);
    }

    static bool resolved(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::CARD_RESOLVED) {
                return true;
            }
        }
        return false;
    }

    static QStringList reasonsFor(const char *script)
    {
        rules::CardScriptLibrary library;
        library.addScript("x", script);
        const auto lookup = library.find(QStringLiteral("Test Spell"));
        QStringList reasons;
        if (!lookup) {
            return {QStringLiteral("no script")};
        }
        const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
        reasons = support.vetoReasons;
        for (const rules::AbilitySupport &a : support.abilities) {
            reasons += a.reasons;
        }
        return reasons;
    }

    static QString pt(const Server_Card *card)
    {
        return card->getPT();
    }
};

} // namespace

TEST_F(SharedKeywordPumpTest, ConcertedEffortGivesOnlyTheKeywordsAnOwnCreatureHas)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *flyer = put(players[0], "Test Flyer", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Effort", nullptr, ges), Response::RespOk);
    const int me = players[0]->getPlayerId();
    EXPECT_EQ(game->eotKeywordsOf(me, bear->getId()), QStringList{"Flying"});
    EXPECT_EQ(game->eotKeywordsOf(me, flyer->getId()), QStringList{"Flying"});
}

TEST_F(SharedKeywordPumpTest, AnOpponentsKeywordIsNotSharedWithYouCtrl)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Flyer", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Effort", nullptr, ges), Response::RespOk);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()).isEmpty());
}

TEST_F(SharedKeywordPumpTest, BleedingEffectReadsCreatureCardsInYourGraveyard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Flyer", ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Bleed", nullptr, ges), Response::RespOk);
    EXPECT_EQ(game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()), QStringList{"Flying"});
}

TEST_F(SharedKeywordPumpTest, AGraveyardFlyerIsNotSharedFromTheBattlefieldZone)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Flyer", ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Effort", nullptr, ges), Response::RespOk);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()).isEmpty());
}

TEST_F(SharedKeywordPumpTest, TheSharedPumpUndoesAsOneUnit)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Flyer", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Effort", nullptr, ges), Response::RespOk);
    ASSERT_FALSE(game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()).isEmpty());
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()).isEmpty());
}

TEST_F(SharedKeywordPumpTest, TheKeyPairIsReadForPumpAndPumpAllAndRefusedWhenUnreadable)
{
    const QString head = QStringLiteral("Name:Test Spell\nManaCost:G\nTypes:Sorcery\n");
    auto reasons = [&](const QString &ability) { return reasonsFor((head + ability).toUtf8().constData()); };
    EXPECT_TRUE(reasons("A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | KW$ First Strike & Flying & Landwalk & "
                        "Protection | SharedKeywordsZone$ Battlefield | SharedRestrictions$ Creature.YouCtrl\n")
                    .isEmpty());
    EXPECT_TRUE(reasons("A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | KW$ Flying | SharedKeywordsZone$ Graveyard | "
                        "SharedRestrictions$ Creature.YouCtrl\n")
                    .isEmpty());
    EXPECT_TRUE(reasons("A:SP$ PumpAll | ValidCards$ Card.Self | KW$ Flying | SharedKeywordsZone$ Hand,Battlefield | "
                        "SharedRestrictions$ Creature.YouCtrl\n")
                    .isEmpty());
    EXPECT_TRUE(reasons("A:SP$ Pump | Defined$ Self | KW$ Flying & Haste | SharedKeywordsZone$ Battlefield | "
                        "SharedRestrictions$ Creature.YouCtrl\n")
                    .isEmpty());
    // The library is hidden (only a restriction naming one card reads it: t8-826d); a missing restriction or a lone
    // restriction is unreadable.
    EXPECT_TRUE(reasons("A:SP$ Pump | Defined$ Self | KW$ Flying | SharedKeywordsZone$ Library | "
                        "SharedRestrictions$ Creature.YouCtrl\n")
                    .contains("param:Pump.SharedKeywordsZone"));
    EXPECT_TRUE(reasons("A:SP$ PumpAll | ValidCards$ Creature | KW$ Flying | SharedKeywordsZone$ Battlefield\n")
                    .contains("param:PumpAll.SharedRestrictions"));
    EXPECT_TRUE(reasons("A:SP$ PumpAll | ValidCards$ Creature | KW$ Flying | SharedRestrictions$ Creature\n")
                    .contains("param:PumpAll.SharedRestrictions"));
    // A keyword the pump cannot give is still refused.
    EXPECT_FALSE(reasons("A:SP$ PumpAll | ValidCards$ Creature | KW$ Banana | SharedKeywordsZone$ Battlefield | "
                         "SharedRestrictions$ Creature\n")
                     .isEmpty());
}

TEST_F(SharedKeywordPumpTest, MajesticMyriarchGainsOnlyTheKeywordsAnotherCreatureYouControlHas)
{
    startGame();
    Server_Card *myriarch = put(players[0], "Majestic Myriarch", ZoneNames::TABLE);
    ASSERT_NE(myriarch, nullptr);
    put(players[0], "Test Flyer", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    goToPhaseAndResolveOffers(players[0], 4);
    EXPECT_EQ(game->eotKeywordsOf(players[0]->getPlayerId(), myriarch->getId()), QStringList{"Flying"});
}

TEST_F(SharedKeywordPumpTest, MajesticMyriarchGainsNothingWhenNoCreatureYouControlHasAKeyword)
{
    startGame();
    Server_Card *myriarch = put(players[0], "Majestic Myriarch", ZoneNames::TABLE);
    ASSERT_NE(myriarch, nullptr);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Flyer", ZoneNames::TABLE);
    goToPhaseAndResolveOffers(players[0], 4);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), myriarch->getId()).isEmpty());
}

TEST_F(SharedKeywordPumpTest, SproutwatchDryadReadsAFlyerInYourHand)
{
    startGame();
    Server_Card *dryad = put(players[0], "Sproutwatch Dryad", ZoneNames::TABLE);
    ASSERT_NE(dryad, nullptr);
    ASSERT_NE(fetch(players[0], "Test Flyer"), nullptr); // stays in the hand
    goToPhaseAndResolveOffers(players[0], 4);
    EXPECT_EQ(game->eotKeywordsOf(players[0]->getPlayerId(), dryad->getId()), QStringList{"Flying"});
}

TEST_F(SharedKeywordPumpTest, SproutwatchDryadIgnoresAFlyerOutsideTheHandAndBattlefield)
{
    startGame();
    Server_Card *dryad = put(players[0], "Sproutwatch Dryad", ZoneNames::TABLE);
    ASSERT_NE(dryad, nullptr);
    put(players[0], "Test Flyer", ZoneNames::GRAVE);
    goToPhaseAndResolveOffers(players[0], 4);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), dryad->getId()).isEmpty());
}
