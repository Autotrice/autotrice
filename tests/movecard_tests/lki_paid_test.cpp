/** @file sac_discard_mode_test.cpp
 *  @brief LKI-PAID: RememberSacrificed$ / RememberDiscarded$ keep the cards and their last-known values for later
 * links. Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/rules/zone_move_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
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

// clang-format off
const char *kScripts[][2] = {
    // Forge-syntax shapes of Eldrazi Monument / Scapeshift / God-Eternal Bontu / Windfall (made-up names).
    {"mon", "Name:Test Monument\nManaCost:1\nTypes:Sorcery\nA:SP$ Sacrifice | Defined$ You | SacValid$ Creature | RememberSacrificed$ True | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$CardPower\n"},
    {"shift", "Name:Test Shift\nManaCost:1\nTypes:Sorcery\nA:SP$ Sacrifice | Defined$ You | Amount$ 2 | SacValid$ Creature | RememberSacrificed$ True | Optional$ True | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Amount\n"},
    {"slide", "Name:Test Slide\nManaCost:1\nTypes:Sorcery\nA:SP$ Sacrifice | Defined$ You | Amount$ SacX | SacValid$ Creature | RememberSacrificed$ True | Optional$ True | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Amount\nSVar:SacX:Count$Valid Creature.YouCtrl\n"},
    {"wind", "Name:Test Wind\nManaCost:1\nTypes:Sorcery\nA:SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | DiscardValid$ Creature | RememberDiscarded$ True | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$CardManaCost\n"},
    {"rean", "Name:Test Reanimate\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | GainControl$ True | ValidTgts$ Creature | ChangeNum$ 1 | RememberLKI$ True | SubAbility$ DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ X | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:RememberedLKI$CardManaCost\n"},
    {"colossus", "Name:Test Colossus\nManaCost:3 G G\nTypes:Creature Golem\nPT:5/5\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // fix-1946: ForgetRemembered$ clears the whole remembered list, and the later link moves nothing.
    {"forget", "Name:Test Forget\nManaCost:1\nTypes:Sorcery\n"
     "A:SP$ Sacrifice | Defined$ You | Amount$ 2 | SacValid$ Creature | RememberSacrificed$ True | SubAbility$ DBPlay\n"
     "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidSA$ Spell | ForgetRemembered$ True | WithoutManaCost$ True | "
     "Amount$ 1 | SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Hand\n"},
    // fix-1946: ImprintPlayed$ is kept only when the Play really cast the card; the later "if not imprinted" link
    // returns it. An earlier link here moves the card out of the Play's ValidZone$ first, so the cast is skipped.
    {"mirror", "Name:Test Mirror\nManaCost:1\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | ChangeNum$ 1 | "
     "Mandatory$ True | Hidden$ True | RememberChanged$ True | SubAbility$ DBHand\n"
     "SVar:DBHand:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
     "SubAbility$ DBPlay\n"
     "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidZone$ Exile | ValidSA$ Spell | ImprintPlayed$ True | "
     "WithoutManaCost$ True | SubAbility$ DBBack\n"
     "SVar:DBBack:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
     "SVar:X:Count$ImprintedSize\n"},
    // fix-1946: ForgetChanged$ drops remembered cards but leaves what an earlier Imprint$ kept.
    {"imprint", "Name:Test Imprint\nManaCost:1\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | Imprint$ True | "
     "SubAbility$ DBMove\n"
     "SVar:DBMove:DB$ ChangeZoneAll | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | "
     "ForgetChanged$ True | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
     "SVar:X:Count$ImprintedSize\n"},
};
// clang-format on

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Monument", "Test Shift", "Test Slide", "Test Wind", "Test Reanimate",
                             "Test Colossus", "Test Forget", "Test Mirror", "Test Imprint"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LkiPaidTest : public ::testing::Test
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
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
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
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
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

    /// Answers the pending prompt with option index @p option (0 is the first option: yes / the first card).
    void answerPrompt(unsigned option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        Command_PromptResponse answer;
        answer.set_prompt_id(pending->promptId);
        answer.add_option(option);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, ges), Response::RespOk);
        ges.sendToGame(game);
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
};

int handSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::HAND)->getCards().size();
}

int count(Server_Player *p, const char *zoneName, const QString &name)
{
    int n = 0;
    for (const Server_Card *c : p->getZones().value(zoneName)->getCards()) {
        n += c->getName() == name ? 1 : 0;
    }
    return n;
}

TEST(LkiPaidSupportTest, RememberParamsAreSupported)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Sacrifice | SacValid$ Creature | RememberSacrificed$ True")),
              QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ Sacrifice | SacValid$ Creature | RememberSacrificed$ False"))
            .isEmpty());
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ Discard | Mode$ Hand | Defined$ You | RememberDiscarded$ True")),
        QStringList{});
}

TEST(LkiPaidSupportTest, RememberLKIOnTargetedChangeZoneIsSupported)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QString base = "DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | GainControl$ True | "
                         "ValidTgts$ Creature | RememberLKI$ ";
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(base + "True")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(base + "False")).isEmpty());
}

TEST(LkiPaidSupportTest, RememberLkiIsNotRememberTargets)
{
    // #1946.6: RememberLKI$ is its own flag, so the RememberTargets$ gate (targeted moves only) doesn't hide it.
    const rules::ZoneMoveSpec lki = rules::ZoneMoveSpec::parse(
        rules::ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | RememberLKI$ True"));
    EXPECT_TRUE(lki.rememberLki);
    EXPECT_FALSE(lki.rememberTargets);
    const rules::ZoneMoveSpec targets = rules::ZoneMoveSpec::parse(
        rules::ScriptAbility::parse("DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | RememberTargets$ True"));
    EXPECT_TRUE(targets.rememberTargets);
    EXPECT_FALSE(targets.rememberLki);
}

TEST_F(LkiPaidTest, ReanimatedCreatureLosesLifeEqualToItsManaValue)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Reanimate", ZoneNames::HAND);
    Server_Card *target = place(players[1], "Test Colossus", ZoneNames::GRAVE);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(target, nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(players[1]->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_target_card_id(target->getId());
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }
    const int life = players[0]->getCounters().value(0)->getCount();
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Colossus"), 1);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life - 5) << "mana value 5 of the reanimated creature";
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Colossus"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Colossus"), 0);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life);
}

TEST_F(LkiPaidTest, SacrificedCreatureKeepsItsPowerForTheDraw)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Monument", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int hand = handSize(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "one candidate, nothing to choose";
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(handSize(players[0]), hand + 3) << "power 3 of the sacrificed bear";
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(LkiPaidTest, OptionalSacrificeIsUpToAmountAndRemembersTheCount)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Shift", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    }
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int hand = handSize(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.kind, PromptSpec::PickCards);
    EXPECT_EQ(pending->spec.min, 0);
    EXPECT_EQ(pending->spec.max, 2);
    Command_PromptResponse answer;
    answer.set_prompt_id(pending->promptId);
    answer.add_option(0);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc2, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(handSize(players[0]), hand + 1) << "Remembered$Amount is the one card sacrificed";
}

// EXPR-AMOUNTS-3: Amount$ is a count worked out when the spell resolves (Landslide, Last-Ditch Effort).
TEST_F(LkiPaidTest, SacrificeAmountCountsTheCreaturesYouControl)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Slide", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    }
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int hand = handSize(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.kind, PromptSpec::PickCards);
    EXPECT_EQ(pending->spec.min, 0);
    EXPECT_EQ(pending->spec.max, 3) << "any number of the three creatures";
    Command_PromptResponse answer;
    answer.set_prompt_id(pending->promptId);
    answer.add_option(0);
    answer.add_option(1);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc2, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 2);
    EXPECT_EQ(handSize(players[0]), hand + 2);
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 3);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(LkiPaidTest, DecliningTheOptionalSacrificeRemembersNothing)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Shift", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    }
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int hand = handSize(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    Command_PromptResponse answer;
    answer.set_prompt_id(pending->promptId);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc2, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(LkiPaidTest, DiscardedCardKeepsItsManaValueForTheDraw)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Wind", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::HAND), nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int hand = handSize(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(handSize(players[0]), hand - 1 + 2) << "mana value 2 of the discarded bear";
}

// fix-1946 #1946.1: ForgetRemembered$ clears the whole remembered list, not only the card it cast.
TEST_F(LkiPaidTest, PlayForgetRememberedClearsTheWholeList)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Forget", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int hand = handSize(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "which of the two remembered cards to cast";
    answerPrompt(0);
    // one bear was cast (it is a spell on the stack); the other stays in the graveyard: the later return link saw
    // nothing remembered.
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(handSize(players[0]), hand) << "nothing came back to hand";
}

// fix-1946 #1946.2: ImprintPlayed$ is kept only when the Play really cast the card. The earlier link moves the card
// out of the Play's ValidZone$, so the cast is skipped and nothing is imprinted.
TEST_F(LkiPaidTest, SkippedCastIsNotImprintedPlayed)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Mirror", ZoneNames::HAND);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int life = players[0]->getCounters().value(0)->getCount();
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life)
        << "the Play did not cast the bear (it had left exile), so it was not imprinted";
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
}

// fix-1946 #1946.4: ChangeZoneAll ForgetChanged$ drops remembered cards but leaves the imprinted set alone.
TEST_F(LkiPaidTest, ChangeZoneAllForgetChangedKeepsImprintedCards)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Imprint", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::GRAVE), nullptr);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    const int life = players[0]->getCounters().value(0)->getCount();
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(0)->getCount(), life + 1)
        << "the imprinted bear is still there after ForgetChanged";
}

} // namespace
