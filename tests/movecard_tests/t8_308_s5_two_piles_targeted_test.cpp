/** @file t8_308_s5_two_piles_targeted_test.cpp
 *  @brief T8-308-s5: a TwoPiles whose Separator$ is the player an earlier link targeted, and a library search bounded
 *         by ChooseFromDefined$ Remembered (Phyrexian Portal shape). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

using namespace rules;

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
    {"portal",
     "Name:Test Portal\nManaCost:3\nTypes:Sorcery\n"
     "A:SP$ PeekAndReveal | ValidTgts$ Opponent | Defined$ You | PeekAmount$ 10 | RememberPeeked$ True | NoPeek$ True "
     "| "
     "NoReveal$ True | ConditionCheckSVar$ X | ConditionSVarCompare$ GE10 | SubAbility$ DBTwoPiles\n"
     "SVar:DBTwoPiles:DB$ TwoPiles | Defined$ You | DefinedCards$ Remembered | Separator$ Targeted | FaceDown$ True | "
     "ConditionCheckSVar$ X | ConditionSVarCompare$ GE10 | ChosenPile$ DBHand | UnchosenPile$ DBExile\n"
     "SVar:DBHand:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | ChangeNum$ 1 | "
     "ChooseFromDefined$ Remembered | Mandatory$ True | Shuffle$ True\n"
     "SVar:DBExile:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Exile\n"
     "SVar:X:Count$ValidLibrary Card.YouOwn\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Portal", "main");
    for (int i = 0; i < 29; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TwoPilesTargetedTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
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

    void startGame(bool commander = false, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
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

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    /// Answers the pending question as @p responder, keeping its option labels and text in `asked`.
    void reply(Server_Player *responder, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        ASSERT_EQ(pending->responderId, responder->getPlayerId());
        asked.append(pending->spec.text);
        for (const PromptOption &option : pending->spec.options) {
            asked.append(option.label);
        }
        ASSERT_EQ(answer(responder, pending->promptId, options, ges), Response::RespOk);
    }

    static bool onTable(Server_Player *player, const Server_Card *card)
    {
        return zone(player, ZoneNames::TABLE)->getCards().contains(const_cast<Server_Card *>(card));
    }

    bool cantBlock(Server_Player *player, const Server_Card *card) const
    {
        return game->eotKeywordsOf(player->getPlayerId(), card->getId())
            .contains(QString::fromLatin1(rules::kPumpCantBlock));
    }

    static QString notices(const GameEventStorage &ges)
    {
        QString all;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                all += QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).DebugString());
            }
        }
        return all;
    }

    QStringList asked;
};

TEST_F(TwoPilesTargetedTest, TheTargetedPlayerSeparatesAndTheChosenPileIsSearchedWhileTheOtherIsExiled)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Portal", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    ResponseContainer arc(0);
    GameEventStorage aes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, arc, aes), Response::RespOk);
    const int libraryBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    const QList<Server_Card *> top = zone(players[0], ZoneNames::DECK)->getCards().mid(0, 10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 8) {
        const PendingResolve *pending = game->getPendingResolve();
        Server_Player *responder = nullptr;
        for (Server_Player *p : players) {
            if (p && p->getPlayerId() == pending->responderId) {
                responder = p;
            }
        }
        ASSERT_NE(responder, nullptr);
        GameEventStorage e;
        reply(responder, {0}, e);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size() +
                  zone(players[0], ZoneNames::DECK)->getCards().size() + 1,
              libraryBefore);
    EXPECT_GT(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(TwoPilesTargetedTest, UndoRestoresLibraryHandAndExile)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Portal", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    ResponseContainer arc(0);
    GameEventStorage aes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, arc, aes), Response::RespOk);
    const int libraryBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 8) {
        const PendingResolve *pending = game->getPendingResolve();
        Server_Player *responder = nullptr;
        for (Server_Player *p : players) {
            if (p && p->getPlayerId() == pending->responderId) {
                responder = p;
            }
        }
        ASSERT_NE(responder, nullptr);
        GameEventStorage e;
        reply(responder, {0}, e);
    }
    ASSERT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1) << "the resolve took effect";
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(TwoPilesTargetedTest, ALibraryUnderTenCardsResolvesAsANoOpInsteadOfRefusing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Portal", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    ResponseContainer arc(0);
    GameEventStorage aes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, arc, aes), Response::RespOk);
    int guard = 0;
    while (zone(players[0], ZoneNames::DECK)->getCards().size() >= 9 && guard++ < 40) {
        ASSERT_NE(put(players[0], "Test Bear", ZoneNames::EXILE), nullptr);
    }
    ASSERT_LT(zone(players[0], ZoneNames::DECK)->getCards().size(), 10);
    const int libraryBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int exileBefore = zone(players[0], ZoneNames::EXILE)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), exileBefore);
    EXPECT_EQ(notices(ges).indexOf(QStringLiteral("resolve it by hand")), -1);
}

TEST(T8308S5Support, PortalShapeIsSupportedAndOtherPoolsStayRefused)
{
    auto reasonsOf = [](const QString &text) {
        const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
        QStringList all;
        for (const auto &a : s.abilities) {
            all << a.reasons;
        }
        return all.join(QStringLiteral(", "));
    };
    const QString portal = QString::fromLatin1(kScripts[1][1]);
    EXPECT_EQ(reasonsOf(portal).toStdString(), "");
    QString other = portal;
    other.replace(QStringLiteral("ChooseFromDefined$ Remembered"), QStringLiteral("ChooseFromDefined$ Imprinted"));
    EXPECT_NE(reasonsOf(other).indexOf(QStringLiteral("param:ChangeZone.ChooseFromDefined")), -1);
    // An EACH search can't honour ChooseFromDefined$ Remembered.
    QString each = portal;
    each.replace(QStringLiteral("ChangeType$ Card"), QStringLiteral("ChangeType$ EACH Land & Creature"));
    EXPECT_NE(reasonsOf(each).indexOf(QStringLiteral("param:ChangeZone.ChooseFromDefined")), -1);
    // A Separator$ that names a target no earlier link took stays refused.
    QString noTarget = portal;
    noTarget.replace(QStringLiteral("ValidTgts$ Opponent | "), QString());
    EXPECT_NE(reasonsOf(noTarget).indexOf(QStringLiteral("defined:TwoPiles.Targeted")), -1);
}

} // namespace
