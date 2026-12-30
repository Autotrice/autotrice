/** @file play_permission_test.cpp
 *  @brief PLAY-PERMISSION: land-play count, static MayPlay permissions, stored grants and their expiry.
 *         Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"yardpass", "Name:Yard Pass\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Graveyard | MayPlay$ True\n"},
    {"freepass", "Name:Free Pass\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Exile | MayPlay$ True | "
                 "MayPlayWithoutManaCost$ True\n"},
    {"gatepass", "Name:Gate Pass\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Graveyard | MayPlay$ True | "
                 "IsPresent$ Creature.YouCtrl | PresentCompare$ GE1\n"},
    {"altpass",
     "Name:Alt Pass\nManaCost:2\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Graveyard | MayPlay$ True | "
     "MayPlayAltManaCost$ PayLife<ConvertedManaCost> | MayPlayIgnoreType$ True | MayPlayIgnoreColor$ True\n"},
    {"costpass", "Name:Cost Pass\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn | AffectedZone$ Hand,Graveyard,Exile | "
                 "MayPlay$ True | MayPlayWithoutManaCost$ True | MayPlayDontGrantZonePermissions$ True\n"},
    {"sorcery", "Name:Test Sorcery\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"permpass", "Name:Perm Pass\nManaCost:3\nTypes:Planeswalker\n"
                 "S:Mode$ Continuous | Affected$ Card.Permanent+YouOwn | AffectedZone$ Graveyard | MayPlay$ True\n"},
    {"ownerpass", "Name:Owner Pass\nManaCost:2\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Land | AffectedZone$ Graveyard | MayPlay$ True | "
                  "MayPlayPlayer$ CardOwner\n"},
    {"turnpass", "Name:Turn Pass\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Land | AffectedZone$ Graveyard | MayPlay$ True | "
                 "MayPlayPlayer$ ActivePlayer\n"},
    {"flashpass", "Name:Flash Pass\nManaCost:2\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Exile | MayPlay$ True | "
                  "MayPlayWithFlash$ True\n"},
    {"topcombo", "Name:Test Top Combo\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | AffectedZone$ Library | MayLookAt$ You | "
                 "MayPlay$ True\n"},
    {"exilelook",
     "Name:Test Exile Look\nManaCost:2\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Exile | MayLookAt$ You | MayPlay$ True\n"},
    {"exileownerlook", "Name:Test Exile Owner Look\nManaCost:2\nTypes:Enchantment\n"
                       "S:Mode$ Continuous | Affected$ Card | AffectedZone$ Exile | MayLookAt$ You | MayPlay$ True | "
                       "MayPlayPlayer$ CardOwner\n"},
    {"exilerememberlook", "Name:Test Exile Remember Look\nManaCost:2\nTypes:Enchantment\n"
                          "S:Mode$ Continuous | Affected$ Card.IsRemembered | AffectedZone$ Exile | MayLookAt$ You | "
                          "MayPlay$ True\n"},
    {"bothpass", "Name:Both Pass\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Graveyard,Exile | MayPlay$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Yard Pass", "Free Pass", "Gate Pass", "Alt Pass", "Cost Pass",
                             "Test Sorcery", "Perm Pass", "Owner Pass", "Turn Pass", "Flash Pass", "Test Top Combo",
                             "Test Exile Look", "Test Exile Owner Look", "Test Exile Remember Look", "Both Pass"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayPermissionTest : public ::testing::Test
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

    /// Moves the first card called @p name between zones outside any command (not a play); returns the moved card.
    Server_Card *place(Server_Player *player, const QString &name, const char *fromZone, const char *toZone)
    {
        const QList<Server_Card *> cards = zone(player, fromZone)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            Server_Card *card = cards[index];
            if (card->getName() == name) {
                const QList<Server_Card *> before = zone(player, toZone)->getCards();
                CardToMove cm;
                cm.set_card_id(QString(fromZone) == ZoneNames::DECK ? index : card->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, fromZone), {&cm}, zone(player, toZone), 0, 0),
                          Response::RespOk);
                for (Server_Card *c : zone(player, toZone)->getCards()) {
                    if (!before.contains(c)) {
                        return c;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << fromZone;
        return nullptr;
    }

    /// A manual Command_MoveCard through the command path, as a client sends it.
    Response::ResponseCode
    play(Server_Player *player, const char *fromZone, Server_Card *card, const char *toZone = "table")
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(fromZone);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(toZone);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    int landsPlayed(int playerId)
    {
        return game->getTurnHistory()->landPlays.value(playerId, 0);
    }

    QList<serverrules::PlayPermission> permissions(int playerId)
    {
        return serverrules::playPermissionsOf(game, server.library, playerId);
    }

    Server_Player *activePlayer()
    {
        return players[game->getActivePlayer()];
    }
};

int limitNotices(const QuietUserInterface *ui)
{
    return int(ui->notices.count(Event_GameLogNotice::LAND_PLAY_LIMIT));
}

TEST(PlayPermissionParser, ReadsPlainGraveyardAndTopLibraryPermissions)
{
    const auto grave = rules::PlayPermissionStatic::parse(rules::ScriptAbility::parse(QStringLiteral(
        "Mode$ Continuous | Affected$ Land.YouCtrl | AffectedZone$ Graveyard | MayPlay$ True | Description$ x")));
    EXPECT_TRUE(grave.isSupported());
    EXPECT_EQ(grave.zone, QStringLiteral("Graveyard"));
    EXPECT_FALSE(grave.topOnly);

    const auto top = rules::PlayPermissionStatic::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Land.TopLibrary+YouCtrl,Creature.TopLibrary+YouOwn | "
                       "AffectedZone$ Library | MayPlay$ True")));
    EXPECT_TRUE(top.isSupported()) << top.reasons.join(',').toStdString();
    EXPECT_TRUE(top.topOnly);

    const auto notTop = rules::PlayPermissionStatic::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Land.YouCtrl | AffectedZone$ Library | MayPlay$ True")));
    EXPECT_TRUE(notTop.reasons.contains(QStringLiteral("mayplay:library-not-top")));
}

TEST(PlayPermissionParser, PriceWordsAndConditionsAreReadLimitsKeepTheirReasons)
{
    auto parse = [](const char *line) {
        return rules::PlayPermissionStatic::parse(rules::ScriptAbility::parse(QString::fromUtf8(line)));
    };
    const auto free = parse("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Exile | MayPlay$ True | "
                            "MayPlayWithoutManaCost$ True");
    EXPECT_TRUE(free.isSupported());
    EXPECT_TRUE(free.withoutManaCost);
    const auto alt =
        parse("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | MayPlay$ True | MayPlayAltManaCost$ "
              "PayLife<ConvertedManaCost> | MayPlayIgnoreType$ True | MayPlayIgnoreColor$ True");
    EXPECT_TRUE(alt.isSupported()) << alt.reasons.join(',').toStdString();
    EXPECT_EQ(alt.altCost, QStringLiteral("PayLife<ConvertedManaCost>"));
    EXPECT_TRUE(alt.ignoreType);
    EXPECT_TRUE(alt.ignoreColor);
    const auto tax = parse("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | MayPlay$ True | "
                           "RaiseCost$ Discard<1/Card>");
    EXPECT_TRUE(tax.isSupported());
    EXPECT_EQ(tax.raiseCost, QStringLiteral("Discard<1/Card>"));

    const auto gated = parse("Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Graveyard | MayPlay$ True | "
                             "CheckSVar$ X | SVarCompare$ GE3");
    EXPECT_TRUE(gated.isSupported()) << gated.reasons.join(',').toStdString();
    EXPECT_TRUE(gated.condition.conditional);
    // A gate the condition type can't express stays manual under the old reason.
    EXPECT_TRUE(parse("Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Graveyard | MayPlay$ True | CheckSVar$ "
                      "X | SVarCompare$ ZZ")
                    .reasons.contains(QStringLiteral("mayplay:condition")));

    auto reasonsOf = [&](const char *line) { return parse(line).reasons; };
    EXPECT_TRUE(reasonsOf("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | MayPlay$ True | ValidSA$ "
                          "Spell.Teamwork")
                    .contains(QStringLiteral("mayplay:valid-sa")));
    // LIVE-LIMIT: MayPlayLimit$ N on a card's own static is read (server_play_permissions.cpp tracks the per-turn
    // budget); a value that is not a positive number keeps the reason.
    EXPECT_FALSE(
        reasonsOf("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | MayPlay$ True | MayPlayLimit$ 1")
            .contains(QStringLiteral("mayplay:limit")));
    EXPECT_FALSE(
        reasonsOf("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | MayPlay$ True | MayPlayLimit$ 2")
            .contains(QStringLiteral("mayplay:limit")));
    EXPECT_EQ(parse("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | MayPlay$ True | "
                    "MayPlayLimit$ 3")
                  .limit,
              3);
    EXPECT_TRUE(
        reasonsOf("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | MayPlay$ True | MayPlayLimit$ 0")
            .contains(QStringLiteral("mayplay:limit")));
    EXPECT_TRUE(
        reasonsOf("Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | MayPlay$ True | MayPlayLimit$ X")
            .contains(QStringLiteral("mayplay:limit")));
    EXPECT_TRUE(reasonsOf("Mode$ Continuous | Affected$ Card.nonLand | AffectedZone$ Hand | MayPlay$ True")
                    .contains(QStringLiteral("mayplay:zone.Hand")));
    // Not a MayPlay static at all: left to the other statics.
    EXPECT_FALSE(rules::PlayPermissionStatic::parse(
                     rules::ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Creature | AddPower$ 1")))
                     .present);
}

TEST_F(PlayPermissionTest, SecondLandInATurnPostsAnAdvisoryNoticeAndStaysPlayed)
{
    startGame();
    Server_Player *p = activePlayer();
    auto *ui = uis[p->getPlayerId()];
    Server_Card *first = place(p, "Forest", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *second = place(p, "Forest", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);

    EXPECT_EQ(play(p, ZoneNames::HAND, first), Response::RespOk);
    EXPECT_EQ(landsPlayed(p->getPlayerId()), 1);
    EXPECT_EQ(limitNotices(ui), 0);
    EXPECT_EQ(play(p, ZoneNames::HAND, second), Response::RespOk); // never refused
    EXPECT_EQ(landsPlayed(p->getPlayerId()), 2);
    EXPECT_EQ(limitNotices(ui), 1);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 2);

    ServerInfo_PlayerProperties props;
    p->getProperties(props, false);
    EXPECT_EQ(props.play_state().lands_played(), 2);
    EXPECT_EQ(props.play_state().max_land_plays(), 1);

    ASSERT_EQ(nextTurn(p), Response::RespOk); // the count is per turn
    EXPECT_EQ(landsPlayed(p->getPlayerId()), 0);
}

TEST_F(PlayPermissionTest, NonLandsAndAutomationOffCountNothing)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    EXPECT_EQ(play(p, ZoneNames::HAND, bear), Response::RespOk);
    EXPECT_EQ(landsPlayed(p->getPlayerId()), 0);
    delete game;
    game = nullptr;

    startGame(false);
    p = activePlayer();
    Server_Card *forest = place(p, "Forest", ZoneNames::DECK, ZoneNames::HAND);
    EXPECT_EQ(play(p, ZoneNames::HAND, forest), Response::RespOk);
    EXPECT_EQ(landsPlayed(p->getPlayerId()), 0);
    EXPECT_TRUE(permissions(p->getPlayerId()).isEmpty());
    ServerInfo_PlayerProperties props;
    p->getProperties(props, false);
    EXPECT_FALSE(props.has_play_state());
}

TEST_F(PlayPermissionTest, StaticMayPlayListsGraveyardLandsAndCountsTheirPlay)
{
    startGame();
    Server_Player *p = activePlayer();
    const int id = p->getPlayerId();
    Server_Card *inGrave = place(p, "Forest", ZoneNames::DECK, ZoneNames::GRAVE);
    place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    EXPECT_TRUE(permissions(id).isEmpty()); // no source yet

    // Without the permission a land moved by hand from the graveyard is not a land play.
    Server_Card *loose = place(p, "Forest", ZoneNames::DECK, ZoneNames::GRAVE);
    EXPECT_EQ(play(p, ZoneNames::GRAVE, loose), Response::RespOk);
    EXPECT_EQ(landsPlayed(id), 0);

    Server_Card *pass = place(p, "Yard Pass", ZoneNames::DECK, ZoneNames::TABLE);
    const auto perms = permissions(id);
    ASSERT_EQ(perms.size(), 1); // the land only, not the bear
    EXPECT_EQ(perms[0].cardId, inGrave->getId());
    EXPECT_EQ(perms[0].zone, QString(ZoneNames::GRAVE));
    EXPECT_EQ(perms[0].sourceCardId, pass->getId());
    EXPECT_EQ(perms[0].duration, serverrules::PlayDuration::WhileSource);

    ServerInfo_PlayerProperties props;
    p->getProperties(props, false);
    ASSERT_EQ(props.play_state().permissions_size(), 1);
    EXPECT_EQ(props.play_state().permissions(0).card_id(), inGrave->getId());
    EXPECT_EQ(props.play_state().permissions(0).duration(), ServerInfo_PlayPermission::WHILE_SOURCE);

    EXPECT_EQ(play(p, ZoneNames::GRAVE, inGrave), Response::RespOk);
    EXPECT_EQ(landsPlayed(id), 1);
    EXPECT_TRUE(permissions(id).isEmpty()); // the card left the graveyard

    // The opponent's graveyard is not covered ("YouOwn").
    place(players[1 - id], "Forest", ZoneNames::DECK, ZoneNames::GRAVE);
    EXPECT_TRUE(permissions(id).isEmpty());
    place(p, "Yard Pass", ZoneNames::TABLE, ZoneNames::GRAVE); // no second source; nothing changes
}

// AffectedZone$ may name a list: one permission over the graveyard and another over exile.
TEST_F(PlayPermissionTest, AStaticOverTwoZonesListsACardFromEach)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *inGrave = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *inExile = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::EXILE);
    place(p, "Both Pass", ZoneNames::DECK, ZoneNames::TABLE);
    bool sawGrave = false;
    bool sawExile = false;
    for (const serverrules::PlayPermission &perm : permissions(p->getPlayerId())) {
        sawGrave = sawGrave || (perm.cardId == inGrave->getId() && perm.zone == QString(ZoneNames::GRAVE));
        sawExile = sawExile || (perm.cardId == inExile->getId() && perm.zone == QString(ZoneNames::EXILE));
    }
    EXPECT_TRUE(sawGrave);
    EXPECT_TRUE(sawExile);
}

TEST_F(PlayPermissionTest, PermissionEndsWhenItsSourceLeaves)
{
    startGame();
    Server_Player *p = activePlayer();
    place(p, "Forest", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *pass = place(p, "Yard Pass", ZoneNames::DECK, ZoneNames::TABLE);
    EXPECT_EQ(permissions(p->getPlayerId()).size(), 1);
    place(p, pass->getName(), ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_TRUE(permissions(p->getPlayerId()).isEmpty());
}

TEST_F(PlayPermissionTest, PriceVariantsStillListThePermissionAndPayIsByHand)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *forest = place(p, "Forest", ZoneNames::DECK, ZoneNames::EXILE);
    place(p, "Free Pass", ZoneNames::DECK, ZoneNames::TABLE);
    auto perms = permissions(p->getPlayerId());
    ASSERT_EQ(perms.size(), 1);
    EXPECT_EQ(perms[0].cardId, forest->getId());

    Server_Card *grave = place(p, "Forest", ZoneNames::DECK, ZoneNames::GRAVE);
    place(p, "Alt Pass", ZoneNames::DECK, ZoneNames::TABLE);
    perms = permissions(p->getPlayerId());
    ASSERT_EQ(perms.size(), 2);
    EXPECT_EQ(perms[1].cardId, grave->getId());
}

TEST_F(PlayPermissionTest, CostOnlyStaticGrantsNoZonePermission)
{
    // MayPlayDontGrantZonePermissions$ True: a price-only line lists nothing; the cards stay as they were.
    startGame();
    Server_Player *p = activePlayer();
    place(p, "Forest", ZoneNames::DECK, ZoneNames::GRAVE);
    place(p, "Test Bear", ZoneNames::DECK, ZoneNames::EXILE);
    place(p, "Cost Pass", ZoneNames::DECK, ZoneNames::TABLE);
    EXPECT_TRUE(permissions(p->getPlayerId()).isEmpty());
}

TEST_F(PlayPermissionTest, ConditionGatesTheStaticAndLiftsWithTheBoard)
{
    startGame();
    Server_Player *p = activePlayer();
    const int id = p->getPlayerId();
    place(p, "Forest", ZoneNames::DECK, ZoneNames::GRAVE);
    place(p, "Gate Pass", ZoneNames::DECK, ZoneNames::TABLE);
    EXPECT_TRUE(permissions(id).isEmpty()); // no creature yet

    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    EXPECT_EQ(permissions(id).size(), 1);

    place(p, bear->getName(), ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_TRUE(permissions(id).isEmpty()); // the gate is read from the board each time, nothing stored
}

TEST_F(PlayPermissionTest, StoredGrantsExpireByDuration)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    const int id = p->getPlayerId();
    Server_Card *thisTurn = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::EXILE);
    Server_Card *untilNext = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::EXILE);
    Server_Card *whileSource = place(p, "Forest", ZoneNames::DECK, ZoneNames::EXILE);
    Server_Card *source = place(p, "Yard Pass", ZoneNames::DECK, ZoneNames::TABLE);

    auto grant = [&](Server_Card *card, serverrules::PlayDuration duration) {
        serverrules::PlayPermission g;
        g.playerId = id;
        g.cardPlayerId = id;
        g.zone = ZoneNames::EXILE;
        g.cardId = card->getId();
        g.sourcePlayerId = id;
        g.sourceCardId = source->getId();
        g.sourceZone = ZoneNames::TABLE;
        g.duration = duration;
        g.epoch = game->getTurnHistoryEpoch();
        game->getPlayBook().add(g);
    };
    grant(thisTurn, serverrules::PlayDuration::ThisTurn);
    grant(untilNext, serverrules::PlayDuration::UntilYourNextTurn);
    grant(whileSource, serverrules::PlayDuration::WhileSource);
    const auto saved = game->getPlayBook().snapshot();
    EXPECT_EQ(permissions(id).size(), 3);

    ASSERT_EQ(nextTurn(p), Response::RespOk); // the opponent's turn: "this turn" is over, "your next turn" is not
    EXPECT_EQ(permissions(id).size(), 2);
    ASSERT_EQ(nextTurn(other), Response::RespOk); // your next turn begins
    const auto afterOwn = permissions(id);
    ASSERT_EQ(afterOwn.size(), 1);
    EXPECT_EQ(afterOwn[0].cardId, whileSource->getId());

    place(p, "Yard Pass", ZoneNames::TABLE, ZoneNames::GRAVE); // the source leaves
    EXPECT_TRUE(permissions(id).isEmpty());

    game->getPlayBook().restore(saved); // an effect's undo puts the stored grants back
    EXPECT_EQ(game->getPlayBook().all().size(), 3);

    // A card that leaves its zone loses its grant.
    place(p, "Test Bear", ZoneNames::EXILE, ZoneNames::GRAVE);
    EXPECT_LE(permissions(id).size(), 2);
}

TEST_F(PlayPermissionTest, StaticMayPlayPermanentMatchesPermanentsAndRejectsSorceries)
{
    startGame();
    Server_Player *p = activePlayer();
    const int id = p->getPlayerId();
    Server_Card *bear = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *forest = place(p, "Forest", ZoneNames::DECK, ZoneNames::GRAVE);
    Server_Card *sorcery = place(p, "Test Sorcery", ZoneNames::DECK, ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(forest, nullptr);
    ASSERT_NE(sorcery, nullptr);

    place(p, "Perm Pass", ZoneNames::DECK, ZoneNames::TABLE);
    const auto perms = permissions(id);
    ASSERT_EQ(perms.size(), 2);
    QList<int> ids;
    for (const auto &perm : perms) {
        ids.append(perm.cardId);
    }
    EXPECT_TRUE(ids.contains(bear->getId()));
    EXPECT_TRUE(ids.contains(forest->getId()));
    EXPECT_FALSE(ids.contains(sorcery->getId()));

    EXPECT_EQ(play(p, ZoneNames::GRAVE, bear), Response::RespOk);
    EXPECT_EQ(permissions(id).size(), 1);
    EXPECT_EQ(permissions(id).first().cardId, forest->getId());
}

} // namespace

TEST_F(PlayPermissionTest, CardOwnerPermissionIsListedForTheOwnerNotTheHost)
{
    startGame();
    Server_Player *host = players[0];
    Server_Player *other = players[1];
    Server_Card *land = place(other, "Forest", ZoneNames::DECK, ZoneNames::GRAVE);
    place(host, "Forest", ZoneNames::DECK, ZoneNames::GRAVE);
    EXPECT_TRUE(permissions(other->getPlayerId()).isEmpty()); // no source yet
    Server_Card *pass = place(host, "Owner Pass", ZoneNames::DECK, ZoneNames::TABLE);

    const auto theirs = permissions(other->getPlayerId());
    ASSERT_EQ(theirs.size(), 1);
    EXPECT_EQ(theirs[0].cardId, land->getId());
    EXPECT_EQ(theirs[0].sourceCardId, pass->getId());
    // Each land is listed once, for its own owner (card ids are per player, so only the counts tell them apart).
    EXPECT_EQ(permissions(host->getPlayerId()).size(), 1);

    place(host, "Owner Pass", ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_TRUE(permissions(other->getPlayerId()).isEmpty()); // undone with the source
}

TEST_F(PlayPermissionTest, ActivePlayerPermissionFollowsTheTurn)
{
    startGame();
    Server_Player *active = activePlayer();
    Server_Player *other = players[1 - active->getPlayerId()];
    place(active, "Forest", ZoneNames::DECK, ZoneNames::GRAVE);
    place(other, "Forest", ZoneNames::DECK, ZoneNames::GRAVE);
    place(other, "Turn Pass", ZoneNames::DECK, ZoneNames::TABLE);

    // Active player may play the lands in their own graveyard, though the source belongs to the other player.
    EXPECT_EQ(permissions(active->getPlayerId()).size(), 2);
    EXPECT_TRUE(permissions(other->getPlayerId()).isEmpty());
}

TEST_F(PlayPermissionTest, FlashPermissionIsMarkedAndOrdinaryOnesAreNot)
{
    startGame();
    Server_Player *p = activePlayer();
    place(p, "Forest", ZoneNames::DECK, ZoneNames::EXILE);
    place(p, "Flash Pass", ZoneNames::DECK, ZoneNames::TABLE);
    auto perms = permissions(p->getPlayerId());
    ASSERT_EQ(perms.size(), 1);
    EXPECT_TRUE(perms[0].withFlash);

    place(p, "Flash Pass", ZoneNames::TABLE, ZoneNames::GRAVE);
    place(p, "Free Pass", ZoneNames::DECK, ZoneNames::TABLE);
    perms = permissions(p->getPlayerId());
    ASSERT_EQ(perms.size(), 1);
    EXPECT_FALSE(perms[0].withFlash);
}

// MAYLOOKAT-TOPLIB + MAYPLAY: a private look at the player's own top card is enough to play from it; nobody else is
// told about the card.
TEST_F(PlayPermissionTest, PrivateTopLookLetsOnlyTheLookerPlayIt)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    ASSERT_EQ(permissions(p->getPlayerId()).size(), 0); // no look and no reveal yet

    place(p, "Test Top Combo", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *top = zone(p, ZoneNames::DECK)->getCards().first();
    ASSERT_NE(top, nullptr);
    const auto perms = permissions(p->getPlayerId());
    ASSERT_EQ(perms.size(), 1) << "the top card is looked at through the same line";
    EXPECT_EQ(perms[0].cardId, top->getId());
    EXPECT_EQ(perms[0].zone, QString(ZoneNames::DECK));
    EXPECT_FALSE(zone(p, ZoneNames::DECK)->getAlwaysRevealTopCard()) << "the look stays private";
    EXPECT_TRUE(permissions(other->getPlayerId()).isEmpty()) << "the look is private";
}

// MAYLOOKAT on exile: the permitted player is marked as able to see a face-down exiled card they may play, and
// nobody else is.
TEST_F(PlayPermissionTest, ExiledLookMarksTheFaceDownCardForTheLookerOnly)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    Server_Card *hidden = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::EXILE);
    ASSERT_NE(hidden, nullptr);
    hidden->setFaceDown(true);
    place(p, "Test Exile Look", ZoneNames::DECK, ZoneNames::TABLE);

    const auto perms = permissions(p->getPlayerId());
    ASSERT_EQ(perms.size(), 1);
    EXPECT_EQ(perms[0].cardId, hidden->getId());
    EXPECT_TRUE(hidden->mayLookFaceDown(p->getPlayerId()));
    EXPECT_FALSE(hidden->mayLookFaceDown(other->getPlayerId()));
}

// MAYLOOKAT on exile is the looker's alone for the cards they may actually play: another player's face-down exiled
// card, which the selector does not name for them, is not revealed to them.
TEST_F(PlayPermissionTest, ExileLookDoesNotRevealAnotherPlayersFaceDownCard)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    Server_Card *theirs = place(other, "Test Bear", ZoneNames::DECK, ZoneNames::EXILE);
    ASSERT_NE(theirs, nullptr);
    theirs->setFaceDown(true);
    place(p, "Test Exile Look", ZoneNames::DECK, ZoneNames::TABLE); // Card.YouOwn

    EXPECT_TRUE(permissions(p->getPlayerId()).isEmpty());
    EXPECT_FALSE(theirs->mayLookFaceDown(p->getPlayerId())) << "not theirs, so not theirs to look at";
}

// MAYLOOKAT on exile follows MayPlayPlayer$: a card the line hands to another player is revealed to that player
// only.
TEST_F(PlayPermissionTest, ExileLookRevealsOnlyToThePlayerMayPlayPlayerNames)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    Server_Card *theirs = place(other, "Test Bear", ZoneNames::DECK, ZoneNames::EXILE);
    ASSERT_NE(theirs, nullptr);
    theirs->setFaceDown(true);
    place(p, "Test Exile Owner Look", ZoneNames::DECK, ZoneNames::TABLE); // Card + MayPlayPlayer$ CardOwner

    EXPECT_TRUE(permissions(p->getPlayerId()).isEmpty());
    EXPECT_FALSE(theirs->mayLookFaceDown(p->getPlayerId())) << "the owner may play it, not the host";
    const auto perms = permissions(other->getPlayerId());
    ASSERT_EQ(perms.size(), 1);
    EXPECT_TRUE(theirs->mayLookFaceDown(other->getPlayerId()));
}

// MAYLOOKAT on exile does not reveal a face-down card the source does not remember.
TEST_F(PlayPermissionTest, ExileLookDoesNotRevealCardsTheSourceDidNotRemember)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *hidden = place(p, "Test Bear", ZoneNames::DECK, ZoneNames::EXILE);
    ASSERT_NE(hidden, nullptr);
    hidden->setFaceDown(true);
    place(p, "Test Exile Remember Look", ZoneNames::DECK, ZoneNames::TABLE); // Card.IsRemembered

    EXPECT_TRUE(permissions(p->getPlayerId()).isEmpty());
    EXPECT_FALSE(hidden->mayLookFaceDown(p->getPlayerId()));
}
