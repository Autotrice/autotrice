/** @file t8_474_several_targets_for_face_down_and_reveal_test.cpp
 *  @brief t8-474: several targets for face-down and reveal. A SetState turns every arrowed permanent over and skips
 *         one it can't (a double-faced card) instead of cancelling the rest; a PeekAndReveal reveals from every
 *         arrowed player's library and remembers each card. Made-up scripts, plus the real ones when
 *         FORGE_CARDSFOLDER is set.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QMap>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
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
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/3\n"},
    {"villager", "Name:Test Villager\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                 "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Wolf\nTypes:Creature Werewolf\nPT:3/3\n"},
    // Turns up to two target creatures face down (Illithid Harvester's shape).
    {"turndown", "Name:Test Turndown\nManaCost:1 U\nTypes:Instant\n"
                 "A:SP$ SetState | ValidTgts$ Creature | TgtPrompt$ Select any number of target creatures | "
                 "TargetMin$ 0 | TargetMax$ 2 | Mode$ TurnFaceDown\n"},
    // The maximum is an amount worked out from the board (Illithid Harvester, Weaver of Lies).
    {"turncounted", "Name:Test Turn Counted\nManaCost:1 U\nTypes:Instant\n"
                    "A:SP$ SetState | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X | Mode$ TurnFaceDown\n"
                    "SVar:X:Count$Valid Creature\n"},
    // One target only: a card that can't be turned down still refuses the whole effect.
    {"turnone", "Name:Test Turn One\nManaCost:1 U\nTypes:Instant\n"
                "A:SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceDown\n"},
    // Reveals the top card of each of two target players, remembers them, then moves them to their owners' hands.
    {"revealtwo", "Name:Test Reveal Two\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ PeekAndReveal | ValidTgts$ Player | TgtPrompt$ Choose two target players | "
                  "TargetMin$ 2 | TargetMax$ 2 | NoPeek$ True | RememberRevealed$ True | SubAbility$ DBGather\n"
                  "SVar:DBGather:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Library | "
                  "Destination$ Hand | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Turndown", "Test Turn Counted", "Test Turn One", "Test Reveal Two"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Villager", "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Ogre", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8474SeveralTargetsForFaceDownAndRevealTest : public ::testing::Test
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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    /// Moves @p card from where it is to @p to (a card already on the battlefield).
    static Response::ResponseCode moveTo(Server_Player *player, Server_Card *card, const char *to)
    {
        Server_CardZone *from = card->getZone();
        Server_CardZone *dest = zone(player, to);
        if (!from || !dest) {
            return Response::RespContextError;
        }
        CardToMove move;
        move.set_card_id(from->getType() == ServerInfo_Zone::HiddenZone ? int(from->getCards().indexOf(card))
                                                                        : card->getId());
        GameEventStorage ges;
        return player->moveCard(ges, from, {&move}, dest, 0, 0);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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
};

TEST_F(T8474SeveralTargetsForFaceDownAndRevealTest, SupportCheckAcceptsSeveralTargets)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ SetState | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2 | Mode$ TurnFaceDown")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ PeekAndReveal | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2 | NoPeek$ True")),
              QStringList{});
    // An amount is judged when the face's SVars are known: a count the server can read is fine ...
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$Valid Creature")}};
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse(
                             "DB$ SetState | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X | Mode$ TurnFaceDown"),
                         false, &svars),
        QStringList{});
    // ... one it can't count keeps the link manual.
    const QMap<QString, QString> badSvars{{QStringLiteral("X"), QStringLiteral("Bad")}};
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse(
                             "DB$ SetState | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X | Mode$ TurnFaceDown"),
                         false, &badSvars)
            .isEmpty());
}

TEST_F(T8474SeveralTargetsForFaceDownAndRevealTest, TwoTargetsAreTurnedFaceDownAndUndone)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[1], "Test Ogre");
    Server_Card *spell = put(players[0], "Test Turndown", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, ogre), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(bear->getFaceDown());
    EXPECT_TRUE(ogre->getFaceDown());
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(bear->getFaceDown());
    EXPECT_FALSE(ogre->getFaceDown());
}

TEST_F(T8474SeveralTargetsForFaceDownAndRevealTest, ZeroTargetsDoesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Turndown", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_FALSE(bear->getFaceDown());
}

TEST_F(T8474SeveralTargetsForFaceDownAndRevealTest, OneTargetBecomingIllegalIsSkipped)
{
    startGame();
    Server_Card *kept = put(players[0], "Test Bear");
    Server_Card *gone = put(players[1], "Test Ogre");
    Server_Card *spell = put(players[0], "Test Turndown", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, kept), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, gone), Response::RespOk);
    // CR 608.2b: the second target left the battlefield before the spell resolved.
    ASSERT_EQ(moveTo(players[1], gone, ZoneNames::GRAVE), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(kept->getFaceDown());
    EXPECT_FALSE(gone->getFaceDown());
}

TEST_F(T8474SeveralTargetsForFaceDownAndRevealTest, OneRefusedTargetDoesNotCancelTheRest)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *villager = put(players[0], "Test Villager");
    Server_Card *spell = put(players[0], "Test Turndown", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, villager), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(bear->getFaceDown());
    // A double-faced permanent can't be turned face down (CR 712.16): it is skipped, not the whole effect.
    EXPECT_FALSE(villager->getFaceDown());
    // With a single target the refusal stays, so that form is still done by hand.
    Server_Card *villager2 = put(players[0], "Test Villager");
    Server_Card *one = put(players[0], "Test Turn One", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], one, villager2), Response::RespOk);
    GameEventStorage refused;
    EXPECT_NE(resolve(players[0], one, refused), Response::RespOk);
    EXPECT_FALSE(villager2->getFaceDown());
}

TEST_F(T8474SeveralTargetsForFaceDownAndRevealTest, ACountedBoundIsReadFromTheBoard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *other = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Turn Counted", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, other), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(bear->getFaceDown());
    EXPECT_TRUE(other->getFaceDown());
}

TEST_F(T8474SeveralTargetsForFaceDownAndRevealTest, RevealFromTwoTargetedPlayersRemembersBoth)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Reveal Two", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    Server_Card *topOne = zone(players[1], ZoneNames::DECK)->getCards().first();
    Server_Card *topTwo = zone(players[2], ZoneNames::DECK)->getCards().first();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // One public reveal per target player.
    int reveals = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (!event.HasExtension(Event_GameLogNotice::ext)) {
            continue;
        }
        const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
        if (notice.notice_type() != Event_GameLogNotice::LIBRARY_LOOKED) {
            continue;
        }
        ++reveals;
        EXPECT_NE(notice.reason().find("revealed "), std::string::npos) << notice.reason();
    }
    EXPECT_EQ(reveals, 2);
    // Both revealed cards were remembered, and the next link moved them into their owners' hands.
    EXPECT_TRUE(zone(players[1], ZoneNames::HAND)->getCards().contains(topOne));
    EXPECT_TRUE(zone(players[2], ZoneNames::HAND)->getCards().contains(topTwo));
}

TEST_F(T8474SeveralTargetsForFaceDownAndRevealTest, RealCardsNoLongerRaiseTargetsMany)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const char *files[][2] = {
        {"i/illithid_harvester_plant_tadpoles.txt", "Illithid Harvester"},
        {"w/weaver_of_lies.txt", "Weaver of Lies"},
        {"p/parker_luck.txt", "Parker Luck"},
    };
    for (const auto &[file, name] : files) {
        QFile f(folder + QLatin1Char('/') + QString::fromLatin1(file));
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << file;
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(f.readAll()));
        for (const rules::CardFace &face : script.faces) {
            for (const rules::AbilitySupport &ability : rules::checkSupport(face).abilities) {
                EXPECT_FALSE(ability.reasons.contains(QStringLiteral("targets:many")))
                    << name << ' ' << ability.api.toStdString() << ' '
                    << ability.reasons.join(QLatin1Char(',')).toStdString();
            }
        }
    }
}

} // namespace
