/** @file t8_434_effect_remembers_what_it_moved_test.cpp
 *  @brief t8-434 EFFECT-REMEMBERS-WHAT-IT-MOVED: `Clash | RememberClasher$ True` remembers the opposing clasher for a
 *  later link (`Defined$ Remembered` / `NewController$ Remembered`), the way another rememberer of this resolve does.
 *  Scripts are made up.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // RememberClasher$: the losing branch draws for the opposing clasher.
    {"clashremember",
     "Name:Test Clash Remember\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ Clash | RememberClasher$ True | WinSubAbility$ DBWin | OtherwiseSubAbility$ DBLose | SubAbility$ "
     "DBCleanup\n"
     "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"
     "SVar:DBLose:DB$ Draw | Defined$ Remembered | NumCards$ 2\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Only the True flag is read.
    {"clashbadremember", "Name:Test Clash Bad Remember\nManaCost:B\nTypes:Sorcery\n"
                         "A:SP$ Clash | RememberClasher$ Maybe | WinSubAbility$ DBWin\n"
                         "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Clash Remember", "Test Clash Bad Remember"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The reasons a whole face is not automated (empty: it is).
QStringList supportReasons(const char *text)
{
    const rules::FaceSupport support =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
}

class RememberMovedTest : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to (index 0: the top of a library) and returns
    /// it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    /// Moves @p name to the top of @p player's library (the card a clash reveals).
    static Server_Card *putOnTop(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        if (card) {
            move(player, card, ZoneNames::HAND, ZoneNames::DECK);
        }
        return card;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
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

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }
};

TEST_F(RememberMovedTest, RememberClasherIsReadAndTheLosingBranchCanActOnTheOpponent)
{
    startGame();
    // The caster reveals a Forest (mana value 0), the opponent a Bear (2): the caster loses.
    putOnTop(players[0], QStringLiteral("Forest"));
    putOnTop(players[1], QStringLiteral("Test Bear"));
    const int opponentHand = handSize(players[1]);
    const int casterHand = handSize(players[0]);
    Server_Card *spell = put(players[0], QStringLiteral("Test Clash Remember"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    GameEventStorage a1, a2;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, a1), Response::RespOk); // bottom
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk); // top
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[1]), opponentHand + 2) << "the remembered opposing clasher draws";
    EXPECT_EQ(handSize(players[0]), casterHand) << "the caster is not remembered";
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "the losing branch ran";
}

TEST_F(RememberMovedTest, RememberClasherKeepsTheWinBranchWorking)
{
    startGame();
    putOnTop(players[0], QStringLiteral("Test Bear")); // 2
    putOnTop(players[1], QStringLiteral("Forest"));    // 0
    Server_Card *spell = put(players[0], QStringLiteral("Test Clash Remember"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk);
    GameEventStorage a1, a2;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 43) << "the winner's branch ran";
}

TEST_F(RememberMovedTest, RememberClasherOnlyReadsTheTrueFlag)
{
    startGame();
    putOnTop(players[0], QStringLiteral("Test Bear"));
    putOnTop(players[1], QStringLiteral("Forest"));
    Server_Card *spell = put(players[0], QStringLiteral("Test Clash Bad Remember"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(requestOf(ges).has_prompt()) << "RememberClasher$ Maybe is not read";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(RememberMovedTest, SupportCheckReadsRememberClasherAndTheRememberedController)
{
    EXPECT_EQ(supportReasons("Name:Test\nManaCost:B\nTypes:Sorcery\n"
                             "A:SP$ Clash | RememberClasher$ True | WinSubAbility$ DBWin\n"
                             "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"),
              QStringList{});
    EXPECT_TRUE(supportReasons("Name:Test\nManaCost:B\nTypes:Sorcery\n"
                               "A:SP$ Clash | RememberClasher$ Maybe | WinSubAbility$ DBWin\n"
                               "SVar:DBWin:DB$ GainLife | Defined$ You | LifeAmount$ 3\n")
                    .contains(QStringLiteral("param:Clash.RememberClasher")));
    // NewController$ Remembered is read after a clash that remembers its clasher (Captivating Glance) ...
    EXPECT_EQ(supportReasons("Name:Test\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                             "A:SP$ Clash | RememberClasher$ True | OtherwiseSubAbility$ DBOpp\n"
                             "SVar:DBOpp:DB$ GainControl | Defined$ Enchanted | NewController$ Remembered\n"),
              QStringList{});
    // ... and stays manual with no remembered player to name.
    EXPECT_TRUE(supportReasons("Name:Test\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                               "A:SP$ GainControl | Defined$ Enchanted | NewController$ Remembered\n")
                    .contains(QStringLiteral("newController:Remembered")));
    // Captivating Glance's own script (the card this reason is measured on).
    EXPECT_EQ(
        supportReasons("Name:Captivating Glance\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                       "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ "
                       "CaptiveClash | TriggerDescription$ At the beginning of your end step, clash with an opponent.\n"
                       "SVar:CaptiveClash:DB$ Clash | WinSubAbility$ YouControl | OtherwiseSubAbility$ OppControl | "
                       "RememberClasher$ True | SubAbility$ DBCleanup\n"
                       "SVar:YouControl:DB$ GainControl | Defined$ Enchanted | NewController$ You\n"
                       "SVar:OppControl:DB$ GainControl | Defined$ Enchanted | NewController$ Remembered\n"
                       "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"),
        QStringList{});
    // A Draw of Remembered after a clash that does not remember its clasher has no producer either.
    EXPECT_TRUE(supportReasons("Name:Test\nManaCost:B\nTypes:Sorcery\n"
                               "A:SP$ Clash | OtherwiseSubAbility$ DBLose\n"
                               "SVar:DBLose:DB$ Draw | Defined$ Remembered | NumCards$ 2\n")
                    .contains(QStringLiteral("defined:Draw.Remembered-without-producer")));
}

} // namespace
