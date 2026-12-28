// Picked up by the tests/movecard_tests *_test.cpp glob.
/** @file t8_826d_shared_keywords_zone_test.cpp
 *  @brief t8-826d: SharedKeywordsZone$ on Pump naming one card (Mutable Pupa's TriggeredCard, Priest of
 *         Possibility's remembered peek): support check, resolve and undo. Kathril stays manual.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"flyer", "Name:Test Flyer\nManaCost:1 W\nTypes:Creature Bird\nPT:1/1\nK:Flying\n"},
    {"trampler", "Name:Test Trampler\nManaCost:1 G\nTypes:Creature Rhino\nPT:3/3\nK:Trample\n"},
    // Mutable Pupa (forge cardsfolder).
    {"pupa",
     "Name:Mutable Pupa\nManaCost:G\nTypes:Creature Insect\nPT:1/1\nK:Evolve\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigPump | TriggerDescription$ x\n"
     "SVar:TrigPump:DB$ Pump | Defined$ Self | KW$ First Strike & Flying & Deathtouch & Double Strike & Haste & "
     "Hexproof & Indestructible & Lifelink & Menace & Reach & Trample & Vigilance | SharedKeywordsZone$ "
     "Battlefield,Hand,Graveyard,Exile,Library,Command | SharedRestrictions$ Card.TriggeredCard | "
     "Duration$ Perpetual\n"},
    // Priest of Possibility (forge cardsfolder) without Protection in KW$, which the server refuses to read.
    {"priest",
     "Name:Priest of Possibility\nManaCost:1 W\nTypes:Creature Kor Cleric\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigLook | "
     "TriggerDescription$ x\n"
     "SVar:TrigLook:DB$ PeekAndReveal | PeekAmount$ 7 | NoReveal$ True | RememberPeeked$ True | SubAbility$ DBPump\n"
     "SVar:DBPump:DB$ Pump | KW$ First Strike & Flying & Deathtouch & Double Strike & Haste & Hexproof & "
     "Indestructible & Lifelink & Menace & Reach & Trample & Vigilance | SharedKeywordsZone$ Library | "
     "SharedRestrictions$ Card.IsRemembered | Duration$ Perpetual | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBShuffle\n"
     "SVar:DBShuffle:DB$ Shuffle\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Flyer", "Test Flyer", "Test Trampler", "Mutable Pupa", "Priest of Possibility"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8826dTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[1];
    QuietUserInterface *uis[1] = {};
    Server_Game *game = nullptr;
    Server_Player *players[1] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        users[0].set_name("A");
        users[0].set_user_level(ServerInfo_User::IsRegistered);
        uis[0] = new QuietUserInterface(&server, users[0]);
    }

    void TearDown() override
    {
        delete game;
        delete uis[0];
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 1,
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
        game->addPlayer(uis[0], rc, GameRoleInfo{}, false);
        players[0] = qobject_cast<Server_Player *>(game->getPlayers().value(0));
        ASSERT_NE(players[0], nullptr);
        Command_DeckSelect cmd;
        cmd.set_deck(makeDeck());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
        players[0]->setReadyStart(true);
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the hand or library to @p to (at the top when it is the library).
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            if (qstrcmp(from, to) == 0) {
                continue;
            }
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts the first card called @p name on top of the library, wherever it is now.
    static Server_Card *toTop(Server_Player *player, const QString &name)
    {
        for (const Server_Card *c : zone(player, ZoneNames::HAND)->getCards()) {
            if (c->getName() == name) {
                return put(player, name, ZoneNames::DECK);
            }
        }
        if (!put(player, name, ZoneNames::HAND)) {
            return nullptr;
        }
        return put(player, name, ZoneNames::DECK);
    }

    /// Moves @p card from the hand onto the battlefield by a move command and returns the trigger it newly offered.
    Server_Card *enter(Server_Card *card)
    {
        const QList<Server_Card *> offered = zone(players[0], ZoneNames::STACK)->getCards();
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *offer : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (offer->isOfferedTrigger() && !offered.contains(offer)) {
                return offer;
            }
        }
        return nullptr;
    }

    static Server_Card *onTable(Server_Player *p, const QString &name)
    {
        for (Server_Card *c : zone(p, ZoneNames::TABLE)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    Response::ResponseCode resolve(Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }

    /// Answers every question the resolve is waiting on with "nothing picked" (the look is informational).
    void answerLooks()
    {
        while (game->getPendingResolve()) {
            Command_PromptResponse cmd;
            cmd.set_prompt_id(game->getPendingResolve()->promptId);
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
        }
    }

    /// The keywords the perpetual buffs on @p card give.
    QStringList buffKeywords(const Server_Card *card) const
    {
        QStringList keywords;
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.targetCardId == card->getId() &&
                buff.targetPlayerId == card->getZone()->getPlayer()->getPlayerId()) {
                keywords << buff.addKeywords;
            }
        }
        keywords.sort();
        return keywords;
    }
};

QStringList reasonsOfLine(const char *line)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)));
}

TEST_F(T8826dTest, SharedKeywordsZoneSupportOnlyForOneNamedCard)
{
    // One card named by the trigger or the chain's memory: the library may be listed, nothing else is read there.
    EXPECT_EQ(reasonsOfLine("DB$ Pump | Defined$ Self | KW$ Flying & Trample | SharedKeywordsZone$ "
                            "Battlefield,Hand,Graveyard,Exile,Library,Command | SharedRestrictions$ Card.TriggeredCard "
                            "| Duration$ Perpetual"),
              QStringList{});
    EXPECT_EQ(reasonsOfLine("DB$ Pump | KW$ Flying | SharedKeywordsZone$ Library | SharedRestrictions$ "
                            "Card.IsRemembered | Duration$ Perpetual"),
              QStringList{});
    // A library read for any card (a whole deck) stays refused, as does a library zone on a static.
    EXPECT_FALSE(reasonsOfLine("DB$ Pump | KW$ Flying | SharedKeywordsZone$ Library | SharedRestrictions$ "
                               "Creature.YouCtrl | Duration$ Perpetual")
                     .isEmpty());
    EXPECT_FALSE(
        reasonsOfLine("DB$ Pump | KW$ Flying | SharedKeywordsZone$ Library | SharedRestrictions$ Card").isEmpty());
}

TEST_F(T8826dTest, PutCounterSharedKeywordsStayManual)
{
    // Kathril: a keyword counter per shared keyword is not run, so the line keeps its refusal.
    EXPECT_FALSE(reasonsOfLine("DB$ PutCounter | Choices$ Creature.YouCtrl | ChoiceTitle$ Choose a creature | "
                               "SharedKeywords$ Flying & First Strike | SharedKeywordsZone$ Graveyard | "
                               "SharedRestrictions$ Creature.YouOwn | CounterNum$ 1 | RememberAmount$ True")
                     .isEmpty());
}

TEST_F(T8826dTest, PupaGainsNothingFromACreatureWithoutKeywords)
{
    startGame();
    Server_Card *pupa = put(players[0], "Mutable Pupa", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_TRUE(pupa && bear);
    Server_Card *offer = enter(bear);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(offer), Response::RespOk);
    EXPECT_TRUE(buffKeywords(pupa).isEmpty());
}

TEST_F(T8826dTest, PupaGainsOnlyTheKeywordsOfTheCreatureThatEnteredAndUndoes)
{
    startGame();
    Server_Card *pupa = put(players[0], "Mutable Pupa", ZoneNames::TABLE);
    ASSERT_NE(pupa, nullptr);
    Server_Card *flyer = put(players[0], "Test Flyer", ZoneNames::HAND);
    ASSERT_NE(flyer, nullptr);
    Server_Card *offer = enter(flyer);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(offer), Response::RespOk);
    EXPECT_EQ(buffKeywords(pupa), QStringList{QStringLiteral("Flying")});
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(buffKeywords(pupa).isEmpty());
    // A second creature enters: only its own keyword is given, and a bear gives none.
    Server_Card *trampler = put(players[0], "Test Trampler", ZoneNames::HAND);
    ASSERT_NE(trampler, nullptr);
    offer = enter(trampler);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(offer), Response::RespOk);
    EXPECT_EQ(buffKeywords(pupa), QStringList{QStringLiteral("Trample")});
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(buffKeywords(pupa).isEmpty());
}

TEST_F(T8826dTest, PriestGainsTheKeywordsAmongTheTopSevenAndUndoes)
{
    startGame();
    // A flyer, then a trampler, on top of the library; the rest are bears.
    ASSERT_NE(toTop(players[0], "Test Trampler"), nullptr);
    ASSERT_NE(toTop(players[0], "Test Flyer"), nullptr);
    Server_Card *priest = put(players[0], "Priest of Possibility", ZoneNames::HAND);
    ASSERT_NE(priest, nullptr);
    Server_Card *offer = enter(priest);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(offer), Response::RespOk);
    answerLooks();
    EXPECT_EQ(buffKeywords(priest), (QStringList{QStringLiteral("Flying"), QStringLiteral("Trample")}));
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(buffKeywords(priest).isEmpty());
}

} // namespace

TEST_F(T8826dTest, SharedKeywordsAllZonesWithPinnedCardIncludesTheLibrary)
{
    const rules::SharedKeywordSpec spec = rules::SharedKeywordSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("DB$ Pump | KW$ Flying | SharedKeywordsZone$ All | SharedRestrictions$ Card.TriggeredCard | "
                       "Duration$ Perpetual")));
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_TRUE(spec.zones.contains(QStringLiteral("Library")));
}

TEST_F(T8826dTest, SharedProtectionOverTheLibraryStaysRefusedBeforeAnyLook)
{
    // Protection names its own quality, which the server can't read: refused up front, so Priest of Possibility's
    // peek never shows the top seven cards and then aborts without the shuffle.
    EXPECT_FALSE(reasonsOfLine("DB$ Pump | KW$ Flying & Protection | SharedKeywordsZone$ Library | SharedRestrictions$ "
                               "Card.IsRemembered | Duration$ Perpetual")
                     .isEmpty());
    // On the battlefield the choice is made at resolve time, as before.
    EXPECT_EQ(reasonsOfLine("DB$ Pump | KW$ Flying & Protection | SharedKeywordsZone$ Battlefield | "
                            "SharedRestrictions$ Creature.YouCtrl"),
              QStringList{});
}

TEST_F(T8826dTest, PupaIgnoresUnrelatedFaceDownAndPhasedOutCards)
{
    startGame();
    Server_Card *pupa = put(players[0], "Mutable Pupa", ZoneNames::TABLE);
    Server_Card *bystander = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *exiled = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(pupa, nullptr);
    ASSERT_NE(bystander, nullptr);
    ASSERT_NE(exiled, nullptr);
    bystander->setFaceDown(true);
    exiled->setFaceDown(true);
    Server_Card *flyer = put(players[0], "Test Flyer", ZoneNames::HAND);
    ASSERT_NE(flyer, nullptr);
    Server_Card *offer = enter(flyer);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(offer), Response::RespOk);
    EXPECT_EQ(buffKeywords(pupa), QStringList{QStringLiteral("Flying")});
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(buffKeywords(pupa).isEmpty());
}
