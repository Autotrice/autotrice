/** @file t4783_transform_lines_test.cpp
 *  @brief #4783: what a permanent does "as it transforms" (`R:Event$ Transform`) happens however it transforms: by an
 *         effect, as day or night comes, or turned over by hand. A line the server doesn't automate gives a notice that
 *         names the card. Made-up cards in Forge syntax, and the real script of Curse of Leeches.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_phasing.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_support.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

#define NEED_REAL_CARDS()                                                                                              \
    if (realScript(kCurse).isEmpty()) {                                                                                \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 1\n"},
    {"night", "Name:Test Night\nManaCost:1 B\nTypes:Sorcery\nA:SP$ DayTime | Value$ Night\n"},
    {"day", "Name:Test Day\nManaCost:1 W\nTypes:Sorcery\nA:SP$ DayTime | Value$ Day\n"},
    // Not bound to day or night, so its own ability can turn it: a leech that becomes a Curse.
    {"leech", "Name:Test Leech\nManaCost:1 B\nTypes:Creature Leech\nPT:2/2\n"
              "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"
              "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Hex\nTypes:Enchantment Aura Curse\n"
              "K:Enchant:Player\nR:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ Go\n"
              "SVar:Go:DB$ Attach | Object$ Self | PlayerChoices$ Player\n"},
    // A body nobody will ever automate, reached by every way of transforming.
    {"odd", "Name:Test Odd\nManaCost:1 B\nTypes:Creature Human\nPT:2/2\n"
            "A:AB$ SetState | Cost$ 0 | Defined$ Self | Mode$ Transform\n"
            "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Odder\nTypes:Creature Horror\nPT:3/3\n"
            "R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ Go | Description$ As CARDNAME comes, sing.\n"
            "SVar:Go:DB$ SingALoudSong | Defined$ You\n"},
    {"oddwolf", "Name:Test Oddwolf\nManaCost:1 B\nTypes:Creature Human\nPT:2/2\nK:Daybound\n"
                "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Odd Howl\nTypes:Creature Wolf\nPT:3/3\n"
                "K:Nightbound\n"
                "R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ Go | Description$ As CARDNAME comes, howl.\n"
                "SVar:Go:DB$ SingALoudSong | Defined$ You\n"},
    {"seer", "Name:Test Seer\nManaCost:1 B\nTypes:Creature Human\nPT:2/2\nK:Daybound\n"
             "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Night Seer\nTypes:Creature Wolf\nPT:3/3\n"
             "K:Nightbound\nR:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ Go\n"
             "SVar:Go:DB$ Effect | Name$ Emblem - Test Drain | Triggers$ Dies | Duration$ Permanent\n"
             "SVar:Dies:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | "
             "TriggerZones$ Command | Execute$ Drain | TriggerDescription$ Drain 1.\n"
             "SVar:Drain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1\n"},
};

const char *kCurse = "c/curse_of_leeches_leeching_lurker.txt";

QString realScript(const QString &file)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Leech", "Test Odd", "Test Oddwolf", "Test Seer", "Test Bolt", "Test Bolt",
                             "Test Night", "Test Day", "Curse of Leeches"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TransformLinesTest : public ::testing::Test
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
    QStringList notices; ///< "<card>: <reason>" of every log notice a command sent

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        if (const QString text = realScript(kCurse); !text.isEmpty()) {
            server.library.addScript(kCurse, text);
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

    void startGame(bool commander = false)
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
                          .commanderRules = commander,
                          .automateCardEffects = true};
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || QString::fromLatin1(from) == QString::fromLatin1(to)) {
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
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                notices.append(QString::fromStdString(notice.card_name() + ": " + notice.reason()));
            }
        }
        ges.sendToGame(game);
        return response;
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
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// Activates ability @p index of @p card and resolves the ability on the stack.
    void activateAndResolve(Server_Player *player, Server_Card *card, int index)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        ASSERT_EQ(send(player, command), Response::RespOk);
        Server_Card *ability = zone(player, ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(resolveCmd(player, ability), Response::RespOk);
    }

    void cast(Server_Player *player, const char *name)
    {
        Server_Card *spell = place(player, name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(resolveCmd(player, spell), Response::RespOk);
    }

    void turnByHand(Server_Player *player, const Server_Card *card, const char *face)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrActiveFace);
        cmd->set_attr_value(face);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    /// Picks @p chosen in the open player question, or cancels it.
    void answer(Server_Player *player, const Server_Player *chosen)
    {
        const PendingResolve *open = game->getPendingResolve();
        ASSERT_NE(open, nullptr);
        ASSERT_EQ(open->responderId, player->getPlayerId());
        ASSERT_EQ(open->spec.kind, PromptSpec::PickPlayer);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(open->promptId);
        if (!chosen) {
            cmd->set_cancel(true);
        }
        for (int i = 0; chosen && i < open->spec.options.size(); ++i) {
            if (open->spec.options[i].playerId == chosen->getPlayerId()) {
                cmd->add_option(i);
            }
        }
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    bool noticed(const QString &text) const
    {
        return std::any_of(notices.cbegin(), notices.cend(), [&](const QString &n) { return n.contains(text); });
    }

    static bool onTable(Server_Player *player, Server_Card *card)
    {
        return zone(player, ZoneNames::TABLE)->getCards().contains(card);
    }

    /// The real Curse of Leeches on @p player's side at night, showing Leeching Lurker.
    Server_Card *lurker(Server_Player *player)
    {
        Server_Card *card = place(player, "Curse of Leeches", ZoneNames::TABLE);
        cast(players[0], "Test Night");
        EXPECT_EQ(faceName(card), "Leeching Lurker");
        EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing happens as it turns into the Lurker";
        return card;
    }

    QString faceName(const Server_Card *card) const
    {
        const rules::CardFace *face = serverrules::faceOf(server.library, card);
        return face ? face->name : QStringLiteral("<none>");
    }
};

// As night becomes day, Curse of Leeches is attached to a player its controller picks (CR 614.1c, 702.145c).
TEST_F(TransformLinesTest, DayAttachesCurseOfLeechesToTheChosenPlayer)
{
    NEED_REAL_CARDS();
    startGame();
    Server_Card *curse = lurker(players[0]);
    cast(players[0], "Test Day");
    EXPECT_EQ(faceName(curse), "Curse of Leeches");
    ASSERT_NE(game->getPendingResolve(), nullptr) << "its controller is asked for a player";
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    EXPECT_TRUE(onTable(players[0], curse)) << "an Aura that is about to be attached is not put into the graveyard";
    answer(players[0], players[1]);
    EXPECT_EQ(curse->getEnchantedPlayerId(), players[1]->getPlayerId());
    EXPECT_TRUE(onTable(players[0], curse));

    // Undo takes the choice back, then the day with the turn.
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(curse->getEnchantedPlayerId(), -1);
    EXPECT_TRUE(onTable(players[0], curse));
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Night);
    EXPECT_EQ(faceName(curse), "Leeching Lurker");
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(onTable(players[0], curse));
}

// The same as a turn begins: the pick comes before that turn's upkeep, whose trigger reads the enchanted player.
TEST_F(TransformLinesTest, ATurnThatBringsDayAsksBeforeItsUpkeep)
{
    NEED_REAL_CARDS();
    startGame();
    Server_Card *curse = lurker(players[0]);
    for (int i = 0; i < 2; ++i) {
        Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
        ASSERT_NE(bolt, nullptr);
        ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        ASSERT_EQ(moveCmd(players[0], {zone(players[0], ZoneNames::STACK)->getCards().last()}, ZoneNames::STACK,
                          ZoneNames::GRAVE),
                  Response::RespOk);
    }
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    ASSERT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    ASSERT_EQ(faceName(curse), "Curse of Leeches");
    ASSERT_EQ(game->getActivePhase(), 0) << "the turn waits for the answer";
    answer(players[0], players[1]);
    EXPECT_EQ(curse->getEnchantedPlayerId(), players[1]->getPlayerId());
    EXPECT_TRUE(onTable(players[0], curse));
    QStringList offered;
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        offered.append(card->getName());
    }
    EXPECT_TRUE(offered.join(',').contains("Curse of Leeches")) << offered.join(',').toStdString();
}

TEST_F(TransformLinesTest, AnUnansweredPickIsLeftToThePlayers)
{
    NEED_REAL_CARDS();
    startGame();
    Server_Card *curse = lurker(players[0]);
    cast(players[0], "Test Day");
    answer(players[0], nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(curse->getEnchantedPlayerId(), -1);
    EXPECT_TRUE(noticed("Curse of Leeches: the question it asks as it transforms")) << notices.join('\n').toStdString();
}

TEST_F(TransformLinesTest, TurningTheCurseOverByHandAsksToo)
{
    NEED_REAL_CARDS();
    startGame();
    Server_Card *curse = lurker(players[0]);
    turnByHand(players[0], curse, "Curse of Leeches");
    answer(players[0], players[0]);
    EXPECT_EQ(curse->getEnchantedPlayerId(), players[0]->getPlayerId());
}

// By an effect the pick is part of the resolve: one undo takes back the turn and the attachment.
TEST_F(TransformLinesTest, AnEffectAttachesTheCurseItTurnsUpAndUndoTakesBothBack)
{
    startGame();
    Server_Card *leech = place(players[0], "Test Leech", ZoneNames::TABLE);
    ASSERT_NE(leech, nullptr);
    activateAndResolve(players[0], leech, 0);
    answer(players[0], players[1]);
    EXPECT_EQ(faceName(leech), "Test Hex");
    EXPECT_EQ(leech->getEnchantedPlayerId(), players[1]->getPlayerId());
    EXPECT_TRUE(onTable(players[0], leech));
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(faceName(leech), "Test Leech");
    EXPECT_EQ(leech->getEnchantedPlayerId(), -1);
}

// A body that asks nothing runs with the day's change and undoes with it.
TEST_F(TransformLinesTest, NightRunsAnAutomatedBodyAndUndoTakesItBack)
{
    startGame(true); // emblems need the command zone
    Server_Card *seer = place(players[0], "Test Seer", ZoneNames::TABLE);
    ASSERT_NE(seer, nullptr);
    cast(players[0], "Test Night");
    EXPECT_EQ(faceName(seer), "Test Night Seer");
    ASSERT_EQ(zone(players[0], ZoneNames::COMMAND)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::COMMAND)->getCards().first()->getName(), "Emblem - Test Drain");
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(faceName(seer), "Test Seer");
    EXPECT_TRUE(zone(players[0], ZoneNames::COMMAND)->getCards().isEmpty());
}

// A line with a body the server can't run is never skipped in silence, whichever way the permanent transforms.
TEST_F(TransformLinesTest, AnUnsupportedLineIsNoticedHoweverItTransforms)
{
    startGame();
    Server_Card *odd = place(players[0], "Test Odd", ZoneNames::TABLE);
    Server_Card *wolf = place(players[0], "Test Oddwolf", ZoneNames::TABLE);
    ASSERT_NE(odd, nullptr);
    ASSERT_NE(wolf, nullptr);
    const auto times = [&](const QString &text) {
        return std::count_if(notices.cbegin(), notices.cend(), [&](const QString &n) { return n.contains(text); });
    };
    activateAndResolve(players[0], odd, 0);
    EXPECT_EQ(faceName(odd), "Test Odder");
    EXPECT_EQ(times("As Test Odder comes, sing."), 1) << "by an effect\n" << notices.join('\n').toStdString();

    turnByHand(players[0], odd, "Test Odd");
    EXPECT_EQ(times("As Test Odder comes, sing."), 1) << "the front face has no such line";
    turnByHand(players[0], odd, "Test Odder");
    EXPECT_EQ(times("As Test Odder comes, sing."), 2) << "by hand\n" << notices.join('\n').toStdString();

    cast(players[0], "Test Night");
    EXPECT_EQ(faceName(wolf), "Test Odd Howl");
    EXPECT_EQ(times("As Test Odd Howl comes, howl."), 1) << "by night\n" << notices.join('\n').toStdString();
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(faceName(wolf), "Test Oddwolf");
    EXPECT_EQ(times("comes, "), 3) << "undo turns it back without reading the line again";
}

} // namespace
