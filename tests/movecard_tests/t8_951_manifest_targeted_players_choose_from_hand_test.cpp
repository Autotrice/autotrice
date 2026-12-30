/** @file t8_951_manifest_targeted_players_choose_from_hand_test.cpp
 *  @brief Targeted players each manifest cards they choose from their own hand (Kozilek, the Broken Reality)
 *         Uses made-up scripts only.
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

#include <QDir>
#include <QFile>
#include <QFileInfo>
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
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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
    {"kozilek",
     "Name:Test Kozilek\nManaCost:2 U\nTypes:Sorcery\n"
     "A:SP$ Manifest | ValidTgts$ Player | TargetMin$ 0 | Amount$ 2 | TargetMax$ 2 | RememberManifested$ True | "
     "SubAbility$ DBDraw | Choices$ Card.TargetedPlayerOwn | ChoiceZone$ Hand | DefinedPlayer$ Targeted\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Remembered$Amount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 32; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Kozilek", "main");
    return deck.writeToString_Native().toStdString();
}

class HandPlayersTest : public ::testing::Test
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

    static void arrowTo(Server_Player *caster, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

    /// Gives @p player exactly @p n cards in hand by moving library cards (or the surplus to the graveyard).
    static void setHand(Server_Player *player, int n)
    {
        while (zone(player, ZoneNames::HAND)->getCards().size() < n) {
            CardToMove move;
            move.set_card_id(0);
            GameEventStorage ges;
            ASSERT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::HAND), 0, 0),
                Response::RespOk);
        }
        trimHand(player, n);
    }

    /// Shrinks @p player's hand to @p keep cards by moving the rest to the graveyard.
    static void trimHand(Server_Player *player, int keep)
    {
        while (zone(player, ZoneNames::HAND)->getCards().size() > keep) {
            CardToMove move;
            move.set_card_id(zone(player, ZoneNames::HAND)->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                Response::RespOk);
        }
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

int zoneSize(Server_Player *p, const char *name)
{
    return int(p->getZones().value(name)->getCards().size());
}

QList<Server_Card *> faceDownOf(Server_Player *p)
{
    QList<Server_Card *> out;
    for (Server_Card *c : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (c->getFaceDown()) {
            out.append(c);
        }
    }
    return out;
}

// Each target answers its own question (never the caster) and manifests two of its own hand cards; the caster draws
// one card per manifested card; undo restores everything.
TEST_F(HandPlayersTest, EachTargetManifestsTwoFromOwnHandAndCasterDrawsFour)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Kozilek", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    arrowTo(players[0], spell, players[1]);
    arrowTo(players[0], spell, players[2]);
    setHand(players[1], 5);
    setHand(players[2], 4);
    const int hand0 = zoneSize(players[0], ZoneNames::HAND);
    const int hand1 = zoneSize(players[1], ZoneNames::HAND);
    const int hand2 = zoneSize(players[2], ZoneNames::HAND);
    ASSERT_GE(hand1, 3);
    ASSERT_GE(hand2, 3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Event_PromptRequest req = requestOf(ges);
    ASSERT_EQ(req.prompt().options_size(), hand1) << "the first target picks from its own hand";
    EXPECT_EQ(req.prompt().min(), 2);
    EXPECT_EQ(req.prompt().max(), 2);
    GameEventStorage first;
    ASSERT_EQ(answer(players[1], req.prompt().prompt_id(), {0, 1}, first), Response::RespOk);
    req = requestOf(first);
    ASSERT_EQ(req.prompt().options_size(), hand2);
    GameEventStorage second;
    ASSERT_EQ(answer(players[2], req.prompt().prompt_id(), {0, 1}, second), Response::RespOk);
    EXPECT_EQ(faceDownOf(players[1]).size(), 2);
    EXPECT_EQ(faceDownOf(players[2]).size(), 2);
    EXPECT_EQ(zoneSize(players[1], ZoneNames::HAND), hand1 - 2);
    EXPECT_EQ(zoneSize(players[2], ZoneNames::HAND), hand2 - 2);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::HAND), hand0 + 4) << "the caster draws four";
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[1]).isEmpty());
    EXPECT_TRUE(faceDownOf(players[2]).isEmpty());
    EXPECT_EQ(zoneSize(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(zoneSize(players[2], ZoneNames::HAND), hand2);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::HAND), hand0);
}

TEST_F(HandPlayersTest, ASmallHandManifestsWhatItHasAndTheCasterDrawsThatMany)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Kozilek", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    arrowTo(players[0], spell, players[1]);
    arrowTo(players[0], spell, players[2]);
    setHand(players[1], 1);
    setHand(players[2], 4);
    const int hand0 = zoneSize(players[0], ZoneNames::HAND);
    const int hand2 = zoneSize(players[2], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Event_PromptRequest req = requestOf(ges);
    ASSERT_EQ(req.prompt().options_size(), 1);
    EXPECT_EQ(req.prompt().min(), 1);
    GameEventStorage first;
    ASSERT_EQ(answer(players[1], req.prompt().prompt_id(), {0}, first), Response::RespOk);
    req = requestOf(first);
    ASSERT_EQ(req.prompt().options_size(), hand2);
    GameEventStorage second;
    ASSERT_EQ(answer(players[2], req.prompt().prompt_id(), {0, 1}, second), Response::RespOk);
    EXPECT_EQ(faceDownOf(players[1]).size(), 1);
    EXPECT_EQ(faceDownOf(players[2]).size(), 2);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::HAND), hand0 + 3);
}

TEST_F(HandPlayersTest, NoTargetsDrawsNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Kozilek", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setHand(players[1], 4);
    const int hand0 = zoneSize(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(zoneSize(players[0], ZoneNames::HAND), hand0);
    for (Server_Player *p : players) {
        EXPECT_TRUE(faceDownOf(p).isEmpty());
    }
}

TEST_F(HandPlayersTest, CoverageNoLongerReportsChoiceZone)
{
    const rules::FaceSupport s =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kScripts[1][1])).faces[0]);
    ASSERT_FALSE(s.abilities.isEmpty());
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
    EXPECT_FALSE(s.abilities[0].reasons.contains(QStringLiteral("param:Manifest.ChoiceZone")));
    EXPECT_FALSE(s.abilities[0].reasons.contains(QStringLiteral("param:Manifest.Choices")));
}

// Regression: an encoding slip once replaced the em-dash in the modal ModeCost prompt labels with U+0097.
TEST(T8_951_ManifestTargetedHandSource, ModeCostLabelsKeepEmDash)
{
#ifdef COCKATRICE_SOURCE_DIR
    QDir dir(QString::fromUtf8(COCKATRICE_SOURCE_DIR));
#else
    QDir dir = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir();
#endif
    QString path;
    for (int i = 0; i < 4 && path.isEmpty(); ++i) {
        const QString cand = dir.absoluteFilePath(
            QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game/server_card_effects.cpp"));
        if (QFile::exists(cand)) {
            path = cand;
        }
        dir.cdUp();
    }
    ASSERT_FALSE(path.isEmpty());
    QFile f(path);
    ASSERT_TRUE(f.open(QIODevice::ReadOnly));
    const QByteArray bytes = f.readAll();
    EXPECT_FALSE(bytes.contains('\x97')); // lone cp1252 em-dash byte
    EXPECT_FALSE(bytes.contains("\xEF\xBF\xBD"));
}

} // namespace
