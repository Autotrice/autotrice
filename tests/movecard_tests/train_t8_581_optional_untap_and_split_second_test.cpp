/** @file train_t8_581_optional_untap_and_split_second_test.cpp
 *  @brief SPLIT-SECOND and OPTIONAL-UNTAP keyword slices.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// This test is standalone (not in grouped-tests.cmake), so it provides the rng the server library references.
RNG_Abstract *rng = nullptr;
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
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                notices.append(notice.notice_type());
                noticeText.append(QString::fromStdString(notice.card_name() + " " + notice.reason()));
            }
        }
    }
    QList<int> notices;
    QStringList noticeText;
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
    {"grip", "Name:Test Grip\nManaCost:2 G\nTypes:Instant\nK:Split second\n"
             "A:SP$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"},
    {"redspell", "Name:Test Red Spell\nManaCost:R\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\nA:AB$ Draw | Cost$ 0 | NumCards$ 1 | SpellDescription$ Draw "
             "a card.\n"},
    {"tapmana",
     "Name:Tap Rock\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ G | SpellDescription$ Add {G}.\n"},
    {"shackles", "Name:Test Shackles\nManaCost:3\nTypes:Artifact\n"
                 "K:You may choose not to untap CARDNAME during your untap step.\n"},
    {"cycler", "Name:Test Cycler\nManaCost:3 G\nTypes:Creature Beast\nPT:3/3\nK:Cycling:2\n"},
    {"phoenix", "Name:Test Phoenix\nManaCost:2 R\nTypes:Creature Bird\nPT:2/2\nK:Unearth:0\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Grip", "Test Red Spell", "Test Rock", "Tap Rock", "Test Shackles", "Test Cycler", "Test Phoenix"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SplitSecondTest : public ::testing::Test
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
    Response::ResponseCode play(Server_Player *player,
                                const char *fromZone,
                                Server_Card *card,
                                const char *toZone = "table",
                                bool faceDown = false)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(fromZone);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(toZone);
        move->set_x(0);
        move->set_y(0);
        auto *moved = move->mutable_cards_to_move()->add_card();
        moved->set_card_id(card->getId());
        moved->set_face_down(faceDown);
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        GameEventStorage ges;
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    /// Attaches @p card to @p host with a client's Command_AttachCard.
    Response::ResponseCode attach(Server_Player *player, Server_Card *card, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_target_player_id(player->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdAttachCard(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static int counterOf(const Server_Card *card, const char *type)
    {
        const int id = card->counterIdForType(QString::fromLatin1(type));
        return id < 0 ? 0 : card->getCounter(id);
    }

    static int playerCounterOf(const Server_Player *player, const QString &name)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName().compare(name, Qt::CaseInsensitive) == 0) {
                return counter->getCount();
            }
        }
        return 0;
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

TEST(SplitSecondParser, ExpandsToTwoStackZoneStaticsThatAreSupported)
{
    rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Krosan Grip\nManaCost:2 G\nTypes:Instant\nK:Split second\n"
                                                "A:SP$ Destroy | ValidTgts$ Artifact,Enchantment\n"));
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::CardFace &face = script.faces.first();
    int seen = 0;
    for (const rules::ScriptAbility &line : face.statics) {
        const rules::CastRestrictionStatic spec = rules::CastRestrictionStatic::parse(line);
        if (spec.kind == rules::CastRestrictionStatic::CantBeCast ||
            spec.kind == rules::CastRestrictionStatic::CantBeActivated) {
            EXPECT_TRUE(spec.stackZone);
            EXPECT_TRUE(spec.isSupported());
            ++seen;
        }
    }
    EXPECT_EQ(seen, 2);
    rules::CardFace plain;
    EXPECT_TRUE(
        rules::checkStaticLine(plain, rules::ScriptAbility::parse(QStringLiteral(
                                          "Mode$ CantBeCast | ValidCard$ Card | Caster$ Player | EffectZone$ Stack")))
            .isEmpty());
}

TEST_F(SplitSecondTest, WhileOnTheStackNoSpellsOrNonManaAbilitiesButManaAbilitiesAndAfterResolutionAllowed)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Player *other = players[1 - p->getPlayerId()];
    Server_Card *redSpell = place(other, "Test Red Spell", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *rock = place(other, "Test Rock", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *tapRock = place(other, "Tap Rock", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *grip = place(p, "Test Grip", ZoneNames::DECK, ZoneNames::STACK);
    ASSERT_NE(redSpell, nullptr);
    ASSERT_NE(rock, nullptr);
    ASSERT_NE(tapRock, nullptr);
    ASSERT_NE(grip, nullptr);
    const rules::ScriptAbility draw = rules::ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ 0 | NumCards$ 1"));
    EXPECT_FALSE(
        serverrules::castRestriction(game, server.library, other->getPlayerId(), redSpell, ZoneNames::HAND).isEmpty());
    EXPECT_FALSE(serverrules::activationRefusal(game, server.library, other->getPlayerId(), rock, &draw).isEmpty());
    // The caster of the split-second spell is bound too.
    EXPECT_FALSE(serverrules::activationRefusal(game, server.library, p->getPlayerId(), rock, &draw).isEmpty());
    // Mana abilities are not activated abilities this restricts.
    const rules::ScriptAbility mana = rules::ScriptAbility::parse(QStringLiteral("AB$ Mana | Cost$ T | Produced$ G"));
    EXPECT_TRUE(
        serverrules::activationRefusal(game, server.library, other->getPlayerId(), tapRock, &mana, true).isEmpty());
    // Through the command: the activation is refused and nothing is put on the stack.
    const int before = zone(other, ZoneNames::STACK)->getCards().size();
    GameEventStorage ges;
    Command_ActivateAbility cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(rock->getId());
    cmd.set_ability_index(0);
    EXPECT_NE(other->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(other, ZoneNames::STACK)->getCards().size(), before);
    // After the spell leaves the stack both are allowed again.
    ASSERT_EQ(play(p, ZoneNames::STACK, grip, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(
        serverrules::castRestriction(game, server.library, other->getPlayerId(), redSpell, ZoneNames::HAND).isEmpty());
    EXPECT_TRUE(serverrules::activationRefusal(game, server.library, other->getPlayerId(), rock, &draw).isEmpty());
}

TEST_F(SplitSecondTest, TheSplitSecondSpellItselfAndCyclingFromHandAreHandledOnTheStack)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *grip = place(p, "Test Grip", ZoneNames::DECK, ZoneNames::STACK);
    Server_Card *cycler = place(p, "Test Cycler", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(grip, nullptr);
    ASSERT_NE(cycler, nullptr);
    // The spell on the stack never forbids itself being cast or paid for.
    EXPECT_TRUE(serverrules::castRestriction(game, server.library, p->getPlayerId(), grip, ZoneNames::HAND).isEmpty());
    // Cycling is an activated ability in the hand: refused, and the card stays put.
    GameEventStorage ges;
    Command_ActivateAbility cmd;
    cmd.set_zone(ZoneNames::HAND);
    cmd.set_card_id(cycler->getId());
    cmd.set_ability_index(0);
    cmd.set_cycle(true);
    EXPECT_NE(p->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCard(cycler->getId()), cycler);
}

TEST_F(SplitSecondTest, UnearthFromTheGraveyardIsRefusedWhileASplitSecondSpellIsOnTheStack)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *phoenix = place(p, "Test Phoenix", ZoneNames::DECK, ZoneNames::GRAVE);
    ASSERT_NE(phoenix, nullptr);
    place(p, "Test Grip", ZoneNames::DECK, ZoneNames::STACK);
    GameEventStorage ges;
    Command_ActivateAbility cmd;
    cmd.set_zone(ZoneNames::GRAVE);
    cmd.set_card_id(phoenix->getId());
    cmd.set_ability_index(0);
    cmd.set_unearth(true);
    EXPECT_NE(p->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCard(phoenix->getId()), phoenix);
}

TEST_F(SplitSecondTest, AFaceDownCardOnTheStackRestrictsNothing)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *redSpell = place(p, "Test Red Spell", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *grip = place(p, "Test Grip", ZoneNames::DECK, ZoneNames::STACK);
    ASSERT_NE(redSpell, nullptr);
    ASSERT_NE(grip, nullptr);
    grip->setFaceDown(true);
    EXPECT_TRUE(
        serverrules::castRestriction(game, server.library, p->getPlayerId(), redSpell, ZoneNames::HAND).isEmpty());
}

TEST_F(SplitSecondTest, ASplitSecondCardInHandOrOnTheBattlefieldRestrictsNothing)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *grip = place(p, "Test Grip", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *redSpell = place(p, "Test Red Spell", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(grip, nullptr);
    ASSERT_NE(redSpell, nullptr);
    EXPECT_TRUE(
        serverrules::castRestriction(game, server.library, p->getPlayerId(), redSpell, ZoneNames::HAND).isEmpty());
    ASSERT_NE(place(p, "Test Grip", ZoneNames::HAND, ZoneNames::TABLE), nullptr);
    EXPECT_TRUE(
        serverrules::castRestriction(game, server.library, p->getPlayerId(), redSpell, ZoneNames::HAND).isEmpty());
}

TEST_F(SplitSecondTest, ChoosingNotToUntapKeepsTheCardTappedThroughTheUntapStep)
{
    startGame();
    Server_Player *p = activePlayer();
    Server_Card *shackles = place(p, "Test Shackles", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *rock = place(p, "Test Rock", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(shackles, nullptr);
    ASSERT_NE(rock, nullptr);
    auto setAttr = [&](Server_Card *card, CardAttribute attr, const char *value) {
        GameCommand command;
        auto *set = command.MutableExtension(Command_SetCardAttr::ext);
        set->set_zone(ZoneNames::TABLE);
        set->set_card_id(card->getId());
        set->set_attribute(attr);
        set->set_attr_value(value);
        EXPECT_EQ(send(p, command), Response::RespOk);
    };
    setAttr(shackles, AttrTapped, "1");
    setAttr(rock, AttrTapped, "1");
    setAttr(shackles, AttrDoesntUntap, "1");
    ASSERT_TRUE(shackles->getTapped());
    ASSERT_EQ(nextTurn(p), Response::RespOk);
    Server_Player *again = activePlayer();
    ASSERT_NE(again, p);
    ASSERT_EQ(nextTurn(again), Response::RespOk);
    ASSERT_EQ(activePlayer(), p);
    EXPECT_TRUE(shackles->getTapped());
    EXPECT_FALSE(rock->getTapped());
}

TEST(OptionalUntapParser, TheSentenceAndSplitSecondAreRecognisedKeywordsWithNoVeto)
{
    for (const char *text : {"Name:Vedalken Shackles\nManaCost:3\nTypes:Artifact\n"
                             "K:You may choose not to untap CARDNAME during your untap step.\n",
                             "Name:Krosan Grip\nManaCost:2 G\nTypes:Instant\nK:Split second\n"
                             "A:SP$ Draw | NumCards$ 1\n"}) {
        const rules::CardFace face = rules::CardScript::parse(QString::fromLatin1(text)).faces[0];
        const rules::FaceSupport support = rules::checkSupport(face);
        EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(',').toStdString();
        ASSERT_EQ(support.keywordLines.size(), 1);
        EXPECT_TRUE(support.keywordLines[0].recognised);
        // The choice is the player's to make by hand, and is reported so since #3180.
        const QStringList reasons = support.keywordLines[0].reasons;
        EXPECT_EQ(reasons.size(), face.name == QLatin1String("Krosan Grip") ? 0 : 1) << reasons.join(',').toStdString();
    }
}

} // namespace
