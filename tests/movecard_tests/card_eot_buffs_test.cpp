/** @file card_eot_buffs_test.cpp
 *  @brief Tests for until-end-of-turn buffs from Pump and PumpAll (named counters plan, S3).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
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
// The global RNG_Abstract *rng these tests set is defined once in movecard_rng.cpp (grouped target).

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
    {"giant",
     "Name:Test Giant\nManaCost:G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | NumDef$ +3\n"},
    {"gust", "Name:Test Gust\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ Pump | ValidTgts$ Creature | KW$ Flying & Trample | IsCurse$ False\n"},
    {"overrun", "Name:Test Overrun\nManaCost:4 G\nTypes:Sorcery\n"
                "A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | NumAtt$ +2 | NumDef$ +2 | KW$ Trample\n"},
    {"shrivel", "Name:Test Shrivel\nManaCost:B\nTypes:Instant\n"
                "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ -2 | NumDef$ -2 | IsCurse$ True\n"},
    {"crown", "Name:Test Crown\nManaCost:X G\nTypes:Instant\n"
              "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ X | NumDef$ X\nSVar:X:Count$BogusCount\n"},
    {"vigil", "Name:Test Vigil\nManaCost:G\nTypes:Instant\n"
              "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | Duration$ UntilHostLeavesPlay\n"},
    {"ward", "Name:Test Warding\nManaCost:W\nTypes:Instant\n"
             "A:SP$ Pump | ValidTgts$ Creature | KW$ Protection from everything\n"},
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"banner", "Name:Test Banner\nManaCost:2 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Giant", "Test Giant", "Test Gust", "Test Overrun", "Test Shrivel", "Test Crown", "Test Vigil",
          "Test Warding", "Test Bear", "Test Bear", "Test Bear", "Test Banner", "Test Ogre", "Demonic Dread",
          "About Face", "About Face", "Chilling Grasp", "Chilling Grasp"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EotBuffsTest : public ::testing::Test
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
        // PUMP-HIDDEN-KW: real Forge scripts when FORGE_CARDSFOLDER is set (the real-card tests skip without them).
        QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
        if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
            root += QStringLiteral("/forge-gui/res/cardsfolder");
        }
        for (const char *rel : {"d/demonic_dread.txt", "a/about_face.txt", "c/chilling_grasp.txt"}) {
            QFile file(root + QStringLiteral("/") + QString::fromLatin1(rel));
            if (!root.isEmpty() && file.open(QIODevice::ReadOnly)) {
                server.library.addScript(rel, QString::fromUtf8(file.readAll()));
                realCards = true;
            }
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

    /// Takes the first card called @p name from hand or library to @p to.
    Server_Card *put(Server_Player *player, const QString &name, const char *to)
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
        return move(player, inHand, to);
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
        resolveFromUnder(caster, command, ges);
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

TEST_F(EotBuffsTest, PumpBuffsItsTargetAndExpiresWhenTheTurnChanges)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(pt(bear), "2/2");
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Giant", bear, ges), Response::RespOk);
    EXPECT_TRUE(resolved(ges));
    EXPECT_EQ(pt(bear), "5/5");
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->eotSummaryOf(players[0]->getPlayerId(), bear->getId()), "+3/+3");
    ServerInfo_Card info;
    bear->getInfo(&info);
    EXPECT_EQ(info.eot_buffs(), "+3/+3");

    game->setActivePlayer(1);
    EXPECT_EQ(pt(bear), "2/2");
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    ServerInfo_Card after;
    bear->getInfo(&after);
    EXPECT_FALSE(after.has_eot_buffs());
}

TEST_F(EotBuffsTest, TwoPumpsStackAndNegativeAmountsLowerPT)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Giant", bear, ges), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(cast(players[1], "Test Shrivel", bear, ges2), Response::RespOk);
    EXPECT_EQ(pt(bear), "3/3");
    EXPECT_EQ(game->getEotBuffs().size(), 2);
    EXPECT_EQ(game->eotSummaryOf(players[0]->getPlayerId(), bear->getId()), "+1/+1");
}

TEST_F(EotBuffsTest, KeywordsAreRecordedWithoutChangingPT)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Gust", bear, ges), Response::RespOk);
    EXPECT_EQ(pt(bear), "2/2");
    EXPECT_EQ(game->eotKeywordsOf(players[0]->getPlayerId(), bear->getId()), (QStringList{"Flying", "Trample"}));
    EXPECT_EQ(game->eotSummaryOf(players[0]->getPlayerId(), bear->getId()), "Flying, Trample");
}

TEST_F(EotBuffsTest, CombatKeywordsIncludeGrantedKeywordsUntilTheTurnChanges)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Flying"));
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Gust", bear, ges), Response::RespOk);
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains("Flying"));
    EXPECT_TRUE(combatKeywordsOf(server.library, bear).contains("Trample"));
    game->setActivePlayer(1);
    EXPECT_FALSE(combatKeywordsOf(server.library, bear).contains("Flying"));
}

TEST_F(EotBuffsTest, PumpAllBuffsOnlyWhatItsSelectorMatches)
{
    startGame();
    Server_Card *mine1 = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine2 = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Overrun", nullptr, ges), Response::RespOk);
    EXPECT_EQ(pt(mine1), "4/4");
    EXPECT_EQ(pt(mine2), "4/4");
    EXPECT_EQ(pt(theirs), "2/2");
    EXPECT_EQ(game->getEotBuffs().size(), 2);
    EXPECT_EQ(game->eotKeywordsOf(players[0]->getPlayerId(), mine1->getId()), QStringList{"Trample"});
    game->setActivePlayer(1);
    EXPECT_EQ(pt(mine1), "2/2");
    EXPECT_EQ(pt(mine2), "2/2");
}

TEST_F(EotBuffsTest, BuffSitsOnTopOfStatics)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Banner", ZoneNames::TABLE);
    ASSERT_EQ(pt(bear), "3/3");
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Giant", bear, ges), Response::RespOk);
    EXPECT_EQ(pt(bear), "6/6");
    game->setActivePlayer(1);
    EXPECT_EQ(pt(bear), "3/3");
}

TEST_F(EotBuffsTest, UndoRemovesTheBuffAndRestoresPT)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Giant", bear, ges), Response::RespOk);
    ASSERT_EQ(pt(bear), "5/5");
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(pt(bear), "2/2");
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(EotBuffsTest, UndoAfterTheTurnChangedStillSucceeds)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Giant", bear, ges), Response::RespOk);
    game->setActivePlayer(1);
    GameEventStorage undoGes;
    EXPECT_EQ(undo(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(pt(bear), "2/2");
}

TEST_F(EotBuffsTest, ABuffedCardThatLeavesAndReturnsIsNotBuffedAgain)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Giant", bear, ges), Response::RespOk);
    Server_Card *inHand = move(players[0], bear, ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    Server_Card *back = move(players[0], inHand, ZoneNames::TABLE);
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(pt(back), "2/2");
}

TEST_F(EotBuffsTest, ResolvingForAPumpOfANonCardTargetOrWithoutAnArrowIsRefused)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    cast(players[0], "Test Giant", nullptr, ges);
    EXPECT_FALSE(resolved(ges));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(EotBuffsTest, NothingChangesWhenAutomationIsOff)
{
    startGame(false);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    cast(players[0], "Test Giant", bear, ges);
    EXPECT_FALSE(resolved(ges));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(pt(bear), "");
    game->setActivePlayer(1); // must not trip over anything
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(EotBuffsTest, ManualPlayStillWorksWithABuffActive)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Giant", bear, ges), Response::RespOk);
    // #1212: a hand edit is kept on top of the automated P/T: 9/9 typed over the 5/5 shown is +4/+4.
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(bear->getId());
    cmd->set_attribute(AttrPT);
    cmd->set_attr_value("9/9");
    GameEventStorage editGes;
    ASSERT_EQ(send(players[0], command, editGes), Response::RespOk);
    EXPECT_EQ(pt(bear), "9/9");
    game->setActivePlayer(1);
    EXPECT_EQ(pt(bear), "6/6") << "the +3/+3 ended; the player's +4/+4 stays";
}

TEST_F(EotBuffsTest, SimpleCasesAreSupportedAndVariableOnesAreNot)
{
    const QString head = QStringLiteral("Name:Test Spell\nManaCost:G\nTypes:Instant\n");
    auto reasons = [&](const QString &ability) { return reasonsFor((head + ability).toUtf8().constData()); };
    EXPECT_TRUE(reasons("A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | NumDef$ +3\n").isEmpty());
    EXPECT_TRUE(
        reasons("A:SP$ Pump | ValidTgts$ Creature | NumAtt$ -1 | NumDef$ -1 | KW$ Flying & Lifelink\n").isEmpty());
    EXPECT_TRUE(reasons("A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | NumAtt$ 2 | KW$ Trample\n").isEmpty());
    EXPECT_TRUE(reasons("A:SP$ Pump | ValidTgts$ Creature | NumAtt$ X\nSVar:X:Count$BogusCount\n")
                    .contains("count:BogusCount"));
    EXPECT_TRUE(reasons("A:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | Duration$ UntilHostLeavesPlay\n")
                    .contains("param:Pump.Duration"));
    EXPECT_TRUE(reasons("A:SP$ Pump | ValidTgts$ Creature | KW$ Protection from everything\n")
                    .contains("pump-param:KW.Protection from everything"));
    EXPECT_TRUE(reasons("A:SP$ Pump | Defined$ TriggeredCard | NumAtt$ 1\n").contains("defined:Pump.TriggeredCard"));
    EXPECT_TRUE(reasons("A:SP$ Pump | NumAtt$ 1\n").isEmpty()) << "no Defined$ and no arrow: Forge defaults to Self";
}

TEST_F(EotBuffsTest, SpellsWithUnsupportedPumpAreRefused)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    for (const char *name : {"Test Crown", "Test Vigil", "Test Warding"}) {
        GameEventStorage ges;
        cast(players[0], name, bear, ges);
        EXPECT_FALSE(resolved(ges)) << name;
    }
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(pt(bear), "2/2");
}

// PUMP-HIDDEN-KW: the three hidden keywords a Pump grants, with real Forge scripts.
TEST_F(EotBuffsTest, RealCantBlockPumpIsAnEotKeywordAndUndoRemovesIt)
{
    if (!realCards) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Demonic Dread", bear, ges), Response::RespOk);
    ASSERT_TRUE(resolved(ges));
    EXPECT_TRUE(game->eotKeywordsOf(players[1]->getPlayerId(), bear->getId())
                    .contains(QString::fromLatin1(rules::kPumpCantBlock)));
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->eotKeywordsOf(players[1]->getPlayerId(), bear->getId()).isEmpty());
    game->setActivePlayer(1);
}

TEST_F(EotBuffsTest, RealPtSwitchSwapsPowerAndToughnessAndUndoRestoresThem)
{
    if (!realCards) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    ASSERT_EQ(pt(ogre), "3/1");
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "About Face", ogre, ges), Response::RespOk);
    ASSERT_TRUE(resolved(ges));
    EXPECT_EQ(pt(ogre), "1/3");
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(pt(ogre), "3/1");
    // Cast again; the turn ending drops the switch.
    GameEventStorage again;
    ASSERT_EQ(cast(players[0], "About Face", ogre, again), Response::RespOk);
    ASSERT_EQ(pt(ogre), "1/3");
    game->setActivePlayer(1);
    EXPECT_EQ(pt(ogre), "3/1");
}

TEST_F(EotBuffsTest, RealDoesntUntapSkipsExactlyOneUntapAllAndUndoClearsTheMark)
{
    if (!realCards) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    auto untapAll = [&]() {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value("0");
        GameEventStorage ges;
        EXPECT_EQ(send(players[0], command, ges), Response::RespOk);
    };
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Chilling Grasp", ogre, ges), Response::RespOk);
    ASSERT_TRUE(resolved(ges));
    EXPECT_TRUE(ogre->getTapped());
    EXPECT_TRUE(ogre->getDoesntUntap());
    EXPECT_TRUE(ogre->getDoesntUntapOnce());
    untapAll();
    EXPECT_TRUE(ogre->getTapped()) << "the next untap step is skipped";
    EXPECT_FALSE(ogre->getDoesntUntap());
    untapAll();
    EXPECT_FALSE(ogre->getTapped()) << "the one after untaps it";
    // Undo takes the mark and the tap back.
    Server_Card *second = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges2;
    ASSERT_EQ(cast(players[0], "Chilling Grasp", second, ges2), Response::RespOk);
    ASSERT_TRUE(second->getDoesntUntapOnce());
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(second->getDoesntUntap());
    EXPECT_FALSE(second->getDoesntUntapOnce());
    EXPECT_FALSE(second->getTapped());
}

TEST_F(EotBuffsTest, RealHiddenKeywordsAreSupportedAndAutomationOffChangesNothing)
{
    if (!realCards) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(false);
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    GameEventStorage ges;
    cast(players[0], "About Face", ogre, ges);
    EXPECT_FALSE(resolved(ges));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_FALSE(ogre->getDoesntUntapOnce());
    EXPECT_TRUE(reasonsFor("Name:Test Spell\nManaCost:G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ HIDDEN "
                           "CARDNAME can't block.\n")
                    .isEmpty());
}

TEST_F(EotBuffsTest, RealCantBlockRefusesTheBlockerAndUndoAllowsItAgain)
{
    if (!realCards) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage cast1;
    ASSERT_EQ(cast(players[0], "Demonic Dread", bear, cast1), Response::RespOk);
    ASSERT_TRUE(resolved(cast1));
    game->setActivePhase(5);
    Command_DeclareAttacker attackCmd;
    attackCmd.set_card_id(ogre->getId());
    attackCmd.set_defender_player_id(1);
    attackCmd.set_defender_card_id(-1);
    GameEventStorage attackGes;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(attackCmd, rc, attackGes), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    GameEventStorage confirmGes;
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, confirmGes), Response::RespOk);
    game->setActivePhase(6);
    Command_DeclareBlocker block;
    block.set_card_id(bear->getId());
    block.set_attacker_player_id(0);
    block.set_attacker_card_id(ogre->getId());
    GameEventStorage refused;
    EXPECT_NE(players[1]->cmdDeclareBlocker(block, rc, refused), Response::RespOk) << "can't block this turn";
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    GameEventStorage allowed;
    EXPECT_EQ(players[1]->cmdDeclareBlocker(block, rc, allowed), Response::RespOk);
}
