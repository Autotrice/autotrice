/** @file storm_test.cpp
 *  @brief KW-STORM (CR 702.40a): `K:Storm` copies the spell once per other spell cast earlier this turn by any player,
 *         counted when the storm spell is cast. Made-up cards and a real Forge storm script (Grapeshot); zero prior
 *         spells, several, copies and their targets, undo, opponents' spells, a spell cast in response to the trigger,
 *         and automation off.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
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
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"stormbolt",
     "Name:Test Storm Bolt\nManaCost:R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\nK:Storm\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"giver", "Name:Test Storm Giver\nManaCost:2 U\nTypes:Creature Wizard\nPT:2/2\n"
              "S:Mode$ Continuous | Affected$ Instant.YouCtrl,Sorcery.YouCtrl | AffectedZone$ Stack | "
              "AddKeyword$ Storm | Description$ Instant and sorcery spells you cast have storm.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Storm Bolt", "main");
    }
    deck.addCard("Grapeshot", "main");
    deck.addCard("Test Storm Giver", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StormTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};
    bool haveGrapeshot = false;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
        QFile grapeshot(folder + "/g/grapeshot.txt");
        if (!folder.isEmpty() && grapeshot.open(QIODevice::ReadOnly)) {
            server.library.addScript("grapeshot", QString::fromUtf8(grapeshot.readAll()));
            haveGrapeshot = true;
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        resolveFromUnder(player, command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card ? card->getId() : -1);
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int index = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    /// An arrow from @p source on @p from's stack to a card (on whatever zone it is in) or, with no card, to @p to.
    Response::ResponseCode arrowTo(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (target) {
            cmd->set_target_zone(target->getZone()->getName().toStdString());
            cmd->set_target_card_id(target->getId());
        }
        return send(from, command);
    }

    static QList<Server_Card *> copiesOn(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static QList<Server_Arrow *> arrowsFrom(Server_Player *player, const Server_Card *card)
    {
        QList<Server_Arrow *> result;
        for (Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() == card) {
                result.append(arrow);
            }
        }
        return result;
    }
};

/// Casts @p count Test Bolts for @p player, each aimed at @p victim, leaving them on the stack.
#define CAST_BOLTS(player, count)                                                                                      \
    for (int n = 0; n < (count); ++n) {                                                                                \
        Server_Card *prior = place((player), "Test Bolt", ZoneNames::HAND);                                            \
        ASSERT_EQ(moveCmd((player), {prior}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);                    \
    }

/// Casts a storm spell of @p name for players[0], aimed at players[1], and returns it.
#define CAST_STORM(var, name)                                                                                          \
    Server_Card *var = place(players[0], (name), ZoneNames::HAND);                                                     \
    ASSERT_EQ(moveCmd(players[0], {var}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);                        \
    ASSERT_EQ(arrowTo(players[0], var, players[1], nullptr), Response::RespOk)

TEST(StormScript, RealStormGrantorsCarryTheStackStormTrigger)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    int checked = 0;
    for (const char *path :
         {"r/ral_crackling_wit.txt", "s/storm_force_of_nature.txt", "c/crackling_spellslinger.txt"}) {
        QFile file(folder + QLatin1Char('/') + QLatin1String(path));
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        ++checked;
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(file.readAll()));
        ASSERT_FALSE(script.faces.isEmpty()) << path;
        const rules::CardFace &face = script.faces[0];
        EXPECT_TRUE(face.svars.contains(QString::fromLatin1(rules::kStackStormTrigger))) << path;
        EXPECT_TRUE(face.svars.contains(QString::fromLatin1(rules::kStackStormRun))) << path;
        if (face.svars.contains(QString::fromLatin1(rules::kStackStormTrigger))) {
            EXPECT_TRUE(rules::checkTriggerLine(face, rules::effectTriggerLine(face.svars.value(
                                                          QString::fromLatin1(rules::kStackStormTrigger))))
                            .isEmpty())
                << path;
        }
        // The Storm grant is read, not reported as a manual keyword on the stack.
        const rules::FaceSupport support = rules::checkSupport(face);
        for (const rules::AbilitySupport &ability : support.abilities) {
            for (const QString &why : ability.reasons) {
                EXPECT_NE(why, QStringLiteral("static:keyword:zone-keyword:Storm")) << path;
            }
        }
    }
    if (checked == 0) {
        GTEST_SKIP() << "no real storm grantor scripts in FORGE_CARDSFOLDER";
    }
}

TEST(StormScript, ExpandsToASupportedSelfTrigger)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[0][1]));
    ASSERT_EQ(script.faces.size(), 1);
    EXPECT_EQ(script.faces[0].triggers.size(), 1);
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    for (const auto &a : support.abilities) {
        EXPECT_TRUE(a.reasons.isEmpty()) << a.source.toStdString() << ": " << a.reasons.join(",").toStdString();
    }
    for (const auto &k : support.keywordLines) {
        EXPECT_TRUE(k.parsed) << k.reasons.join(",").toStdString();
    }
}

TEST_F(StormTest, FirstSpellOfTheTurnOffersATriggerAndMakesNoCopies)
{
    startGame();
    CAST_STORM(storm, "Test Storm Bolt");
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0]->getName(), "Test Storm Bolt");
    ASSERT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty()) << "no other spell was cast first";
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(storm));
}

TEST_F(StormTest, CopiesOncePerEarlierSpellAndTheCopiesKeepTheTarget)
{
    startGame();
    CAST_BOLTS(players[0], 3);
    CAST_STORM(storm, "Test Storm Bolt");
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    ASSERT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 3) << "three spells came before it";
    for (Server_Card *copy : copies) {
        EXPECT_EQ(copy->getName(), "Test Storm Bolt");
        const QList<Server_Arrow *> arrows = arrowsFrom(players[0], copy);
        ASSERT_EQ(arrows.size(), 1);
        EXPECT_EQ(arrows.first()->getTargetItem(), players[1]);
    }
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a copy is not cast, so it has no storm trigger of its own";
    for (Server_Card *copy : copies) {
        ASSERT_EQ(resolveCmd(players[0], copy), Response::RespOk);
    }
    EXPECT_EQ(life(players[1]), 31);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
}

TEST_F(StormTest, ACopyMayBeAimedAtANewTarget)
{
    startGame();
    CAST_BOLTS(players[0], 1);
    CAST_STORM(storm, "Test Storm Bolt");
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], copies.first());
    ASSERT_EQ(arrows.size(), 1);
    EXPECT_EQ(arrows.first()->getTargetItem(), players[1]);
    Command_DeleteArrow del;
    del.set_arrow_id(arrows.first()->getId());
    GameEventStorage delGes;
    ASSERT_EQ(players[0]->cmdDeleteArrow(del, rc, delGes), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], copies.first(), players[2], nullptr), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], copies.first()), Response::RespOk);
    EXPECT_EQ(life(players[2]), 37) << "the new target took it";
    EXPECT_EQ(life(players[1]), 40) << "and the original target did not";
}

TEST_F(StormTest, OpponentsEarlierSpellsCountToo)
{
    startGame();
    CAST_BOLTS(players[1], 2);
    CAST_BOLTS(players[0], 1);
    CAST_STORM(storm, "Test Storm Bolt");
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(copiesOn(players[0]).size(), 3) << "storm counts every player's spells cast before it";
}

TEST_F(StormTest, ASpellCastInResponseToTheTriggerAddsNoCopy)
{
    startGame();
    CAST_BOLTS(players[0], 1);
    CAST_STORM(storm, "Test Storm Bolt");
    ASSERT_EQ(offers(players[0]).size(), 1);
    CAST_BOLTS(players[1], 1); // an opponent responds to the storm trigger
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(copiesOn(players[0]).size(), 1) << "only the spell cast before the storm spell counts";
}

TEST_F(StormTest, UndoTakesTheCopiesBackAndTheOfferComesBack)
{
    startGame();
    CAST_BOLTS(players[0], 2);
    CAST_STORM(storm, "Test Storm Bolt");
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    ASSERT_EQ(copiesOn(players[0]).size(), 2);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
    EXPECT_EQ(offers(players[0]).size(), 1) << "the storm trigger is offered again";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(copiesOn(players[0]).size(), 2) << "and makes the same number of copies the second time";
}

TEST_F(StormTest, NothingHappensWithAutomationOff)
{
    startGame(false);
    CAST_BOLTS(players[0], 2);
    CAST_STORM(storm, "Test Storm Bolt");
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
}

TEST_F(StormTest, GrantedStormFromAStaticOffersTheTriggerAndCopiesOncePerEarlierSpell)
{
    startGame();
    CAST_BOLTS(players[0], 2);
    // The giver arrives after the earlier spells (their history still counts); the storm spell is the one it grants.
    ASSERT_NE(place(players[0], "Test Storm Giver", ZoneNames::TABLE), nullptr);
    CAST_STORM(spell, "Test Bolt");
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1) << "the stack Storm grant offers the spell's Storm trigger";
    EXPECT_EQ(mine[0]->getName(), "Test Storm Giver") << "the offer is named for the granting card";
    ASSERT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 2) << "two spells came before it";
    for (Server_Card *copy : copies) {
        EXPECT_EQ(copy->getName(), "Test Bolt");
        const QList<Server_Arrow *> arrows = arrowsFrom(players[0], copy);
        ASSERT_EQ(arrows.size(), 1);
        EXPECT_EQ(arrows.first()->getTargetItem(), players[1]);
    }
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    for (Server_Card *copy : copies) {
        ASSERT_EQ(resolveCmd(players[0], copy), Response::RespOk);
    }
    EXPECT_EQ(life(players[1]), 31);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a copy is not cast, so it has no granted Storm trigger";
}

TEST_F(StormTest, GrantedStormUndoTakesTheCopiesBackAndOffersAgain)
{
    startGame();
    CAST_BOLTS(players[0], 1);
    ASSERT_NE(place(players[0], "Test Storm Giver", ZoneNames::TABLE), nullptr);
    CAST_STORM(spell, "Test Bolt");
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    ASSERT_EQ(copiesOn(players[0]).size(), 1);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
    ASSERT_EQ(offers(players[0]).size(), 1) << "the granted Storm trigger is offered again";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(copiesOn(players[0]).size(), 1);
}

TEST_F(StormTest, GrantedStormFirstSpellOfTheTurnMakesNoCopies)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Storm Giver", ZoneNames::TABLE), nullptr);
    CAST_STORM(spell, "Test Bolt");
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
}

TEST_F(StormTest, RealGrapeshotCopiesPerEarlierSpellAndZeroWhenFirst)
{
    startGame();
    if (!haveGrapeshot) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    CAST_STORM(first, "Grapeshot");
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
    ASSERT_EQ(resolveCmd(players[0], first), Response::RespOk);
    EXPECT_EQ(life(players[1]), 39);

    // The same turn: a storm spell cast after Grapeshot copies once for it.
    Server_Card *second = place(players[0], "Test Storm Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {second}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], second, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(copiesOn(players[0]).size(), 1) << "one spell (Grapeshot) was cast before the second one";
}

} // namespace
