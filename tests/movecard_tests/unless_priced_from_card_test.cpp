/** @file unless_priced_from_card_test.cpp
 *  @brief An UnlessCost$ priced from a card (`DefinedCost_*`, `DefinedSACost_*`) is paid as the mana it was priced at
 *         (#4420). Own scripts, made up in Forge syntax; the Real tests read FORGE_CARDSFOLDER, and skip without it.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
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
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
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

/// The cards of the cost the tests price, and the spells and permanents that price it. Made up, in Forge syntax.
const char *kScripts[][2] = {
    // Flash's own shape: put a creature from hand onto the battlefield, sacrifice it unless you pay its cost less {2}.
    {"flash", "Name:Test Flash\nManaCost:1 U\nTypes:Instant\n"
              "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ 1 | "
              "SubAbility$ DBSac | RememberChanged$ True\n"
              "SVar:DBSac:DB$ SacrificeAll | Defined$ Remembered | UnlessCost$ DefinedCost_Remembered_Minus2 | "
              "UnlessPayer$ You | SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // The full cost of the card it returns from the graveyard.
    {"regrow", "Name:Test Regrow\nManaCost:G\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Card.YouOwn | "
               "RememberChanged$ True | SubAbility$ DBPay\n"
               "SVar:DBPay:DB$ GainLife | LifeAmount$ 2 | UnlessCost$ DefinedCost_Remembered | UnlessPayer$ You | "
               "SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bigbear", "Name:Test Bigbear\nManaCost:3 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"greenbear", "Name:Test Greenbear\nManaCost:1 G G\nTypes:Creature Bear\nPT:3/3\n"},
    {"twobear", "Name:Test Twobear\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
    {"xbear", "Name:Test Xbear\nManaCost:X G\nTypes:Creature Bear\nPT:2/2\n"},
    {"hybbear", "Name:Test Hybbear\nManaCost:1 WU\nTypes:Creature Bear\nPT:2/2\n"},
    {"phybear", "Name:Test Phybear\nManaCost:1 GP\nTypes:Creature Bear\nPT:2/2\n"},
    {"freebear", "Name:Test Freebear\nManaCost:no cost\nTypes:Creature Bear\nPT:1/1\n"},
    {"split", "Name:Test Fire\nManaCost:1 R\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\nAlternateMode:Split\n\n"
              "ALTERNATE\n\nName:Test Ice\nManaCost:1 U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    // "Sacrifice this unless you pay its mana cost", on the permanent itself: one with a back face, one a Room.
    {"werebear", "Name:Test Werebear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                 "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigSac\n"
                 "SVar:TrigSac:DB$ Sacrifice | UnlessCost$ DefinedCost_Self | UnlessPayer$ You\n"
                 "AlternateMode:DoubleFaced\n\nALTERNATE\n\n"
                 "Name:Test Wereback\nManaCost:no cost\nColors:green\nTypes:Creature Bear\nPT:4/4\n"
                 "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigSac\n"
                 "SVar:TrigSac:DB$ Sacrifice | UnlessCost$ DefinedCost_Self | UnlessPayer$ You\n"},
    {"room", "Name:Test Lobby\nManaCost:1 G\nTypes:Enchantment Room\n"
             "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigSac\n"
             "SVar:TrigSac:DB$ Sacrifice | UnlessCost$ DefinedCost_Self | UnlessPayer$ You\n"
             "AlternateMode:Split\n\nALTERNATE\n\n"
             "Name:Test Cellar\nManaCost:2 G\nTypes:Enchantment Room\n"},
    {"clone", "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
              "K:ETBReplacement:Copy:DBCopy:Optional\nSVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"},
    {"dayBear", "Name:Test Daybear\nManaCost:2 G\nTypes:Creature Bear\nPT:2/2\nK:Daybound\n"
                "AlternateMode:DoubleFaced\n\nALTERNATE\n\n"
                "Name:Test Nightbear\nManaCost:no cost\nColors:green\nTypes:Creature Bear\nPT:4/4\nK:Nightbound\n"},
    {"twobrid", "Name:Test Twobrid\nManaCost:1 2W\nTypes:Creature Bear\nPT:2/2\n"},
    {"insight", "Name:Test Insight\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"xinsight", "Name:Test Xinsight\nManaCost:X U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
};

/// Every card of the cardsfolder with a `DefinedCost_*` / `DefinedSACost_*` unless cost.
const char *kRealCards[][2] = {
    {"f/flash.txt", "Flash"},
    {"t/tariff.txt", "Tariff"},
    {"i/ice_cave.txt", "Ice Cave"},
    {"p/pendrell_flux.txt", "Pendrell Flux"},
    {"d/disruption_aura.txt", "Disruption Aura"},
    {"e/essence_leak.txt", "Essence Leak"},
};

/// The Forge cardsfolder: FORGE_CARDSFOLDER is the folder itself, or the Forge checkout root.
QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

/// Creatures the real Flash puts onto the battlefield.
const char *kRealCreatures[][2] = {{"c/clone.txt", "Clone"}, {"r/reaper_king.txt", "Reaper King"}};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Flash", "Test Regrow", "Test Bigbear", "Test Greenbear", "Test Twobear", "Test Xbear", "Test Hybbear",
          "Test Phybear", "Test Freebear", "Test Fire // Test Ice", "Test Werebear", "Test Lobby // Test Cellar",
          "Test Insight", "Test Xinsight", "Test Clone", "Test Daybear", "Test Twobrid"}) {
        deck.addCard(name, "main");
    }
    for (const auto &[path, name] : kRealCards) {
        deck.addCard(name, "main");
    }
    for (const auto &[path, name] : kRealCreatures) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

int lifeOf(Server_Player *player)
{
    return player->getCounters().value(0)->getCount();
}

class UnlessPricedFromCardTest : public ::testing::Test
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
        const auto addReal = [this](const char *path) {
            QFile file(cardsFolder() + QStringLiteral("/") + QString::fromLatin1(path));
            if (!cardsFolder().isEmpty() && file.open(QIODevice::ReadOnly)) {
                server.library.addScript(path, QString::fromUtf8(file.readAll()));
            }
        };
        for (const auto &[path, name] : kRealCards) {
            addReal(path);
        }
        for (const auto &[path, name] : kRealCreatures) {
            addReal(path);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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

    Response::ResponseCode graveArrowCmd(Server_Player *from, Server_Card *source, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(from->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = player->cmdUndoResolve(cmd, rc2, ges);
        ges.sendToGame(game);
        return code;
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

    static int mana(Server_Player *player, char letter)
    {
        return player->getCounters().value(ManaTapper::counterIdFor(player, QLatin1Char(letter)))->getCount();
    }

    static void addMana(Server_Player *player, char letter, int count)
    {
        ASSERT_TRUE(
            player->getCounters().value(ManaTapper::counterIdFor(player, QLatin1Char(letter)))->setCount(count));
    }

    Response::ResponseCode tapLand(Server_Player *player, Server_Card *land)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(land->getId());
        cmd->set_ability_index(0);
        return send(player, command);
    }

    /// Answers the pending prompt as its responder with option @p index.
    void answer(int index)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        for (Server_Player *player : players) {
            if (player->getPlayerId() == pending->responderId) {
                Command_PromptResponse response;
                response.set_prompt_id(pending->promptId);
                response.add_option(index);
                GameEventStorage ges;
                ResponseContainer rc2(0);
                ASSERT_EQ(player->cmdPromptResponse(response, rc2, ges), Response::RespOk);
                ges.sendToGame(game);
                return;
            }
        }
        FAIL() << "nobody was asked";
    }

    /// Answers the picks before the pay question with their first option.
    void answerPicks()
    {
        for (int guard = 0;
             guard < 4 && game->getPendingResolve() && game->getPendingResolve()->spec.kind != PromptSpec::UnlessPay;
             ++guard) {
            Command_PromptResponse response;
            response.set_prompt_id(game->getPendingResolve()->promptId);
            response.add_option(0);
            GameEventStorage ges;
            ResponseContainer rc2(0);
            players[0]->cmdPromptResponse(response, rc2, ges); // a refusal shows in the board the test checks
            ges.sendToGame(game);
        }
    }

    [[nodiscard]] QString question() const
    {
        const PendingResolve *pending = game->getPendingResolve();
        return pending && pending->spec.kind == PromptSpec::UnlessPay ? pending->spec.text : QString();
    }

    /// Resolves @p flash with @p creature as the only card in hand, up to the pay question.
    Server_Card *flashIn(const char *creature, const char *flash = "Test Flash")
    {
        Server_Card *card = place(players[0], creature, ZoneNames::HAND);
        Server_Card *spell = place(players[0], flash, ZoneNames::STACK);
        EXPECT_EQ(resolveCmd(players[0], spell), Response::RespOk);
        answerPicks();
        return card;
    }

    /// Resolves Test Regrow on @p name in the graveyard, up to the pay question.
    Response::ResponseCode regrow(const char *name)
    {
        Server_Card *card = place(players[0], name, ZoneNames::GRAVE);
        Server_Card *spell = place(players[0], "Test Regrow", ZoneNames::STACK);
        EXPECT_EQ(graveArrowCmd(players[0], spell, card), Response::RespOk);
        return resolveCmd(players[0], spell);
    }

    static QString zoneOf(const Server_Card *card)
    {
        return card->getZone()->getName();
    }

    static int countOnTable(Server_Player *player, const QString &name)
    {
        int found = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            found += card->getName() == name ? 1 : 0;
        }
        return found;
    }
};

TEST_F(UnlessPricedFromCardTest, PayingTheReducedCostKeepsTheCreatureAndUndoesAsOneStep)
{
    addMana(players[0], 'G', 3);
    Server_Card *bear = flashIn("Test Bigbear");
    EXPECT_TRUE(question().startsWith(QStringLiteral("Pay {1}{G}, or"))) << question().toStdString();
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE)) << "paid: it is not sacrificed";
    EXPECT_EQ(mana(players[0], 'G'), 1);

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(mana(players[0], 'G'), 3);
    EXPECT_EQ(countOnTable(players[0], "Test Bigbear"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(UnlessPricedFromCardTest, AShortPoolAsksAgainAndLandsTappedDuringThePromptPay)
{
    Server_Card *first = place(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *second = place(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *bear = flashIn("Test Bigbear");
    answer(0);
    EXPECT_TRUE(question().startsWith(QStringLiteral("Not enough mana is floating to pay {1}{G};")))
        << question().toStdString();
    ASSERT_EQ(tapLand(players[0], first), Response::RespOk);
    ASSERT_EQ(tapLand(players[0], second), Response::RespOk);
    ASSERT_EQ(mana(players[0], 'G'), 2);
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
    EXPECT_EQ(mana(players[0], 'G'), 0);
}

TEST_F(UnlessPricedFromCardTest, TheReductionNeverTakesColouredMana)
{
    addMana(players[0], 'C', 5);
    addMana(players[0], 'G', 1);
    Server_Card *bear = flashIn("Test Greenbear"); // {1}{G}{G} less {2} is {G}{G}
    EXPECT_TRUE(question().startsWith(QStringLiteral("Pay {G}{G}, or"))) << question().toStdString();
    answer(0);
    EXPECT_TRUE(question().startsWith(QStringLiteral("Not enough mana"))) << "colourless can't pay {G}";
    addMana(players[0], 'G', 2);
    answer(0);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
    EXPECT_EQ(mana(players[0], 'G'), 0);
    EXPECT_EQ(mana(players[0], 'C'), 5);
}

TEST_F(UnlessPricedFromCardTest, ACostReducedToNothingIsPaidWithNothing)
{
    Server_Card *bear = flashIn("Test Twobear");
    EXPECT_TRUE(question().startsWith(QStringLiteral("Pay {0}, or"))) << question().toStdString();
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
}

TEST_F(UnlessPricedFromCardTest, XIsZeroOffTheStack)
{
    addMana(players[0], 'G', 2);
    Server_Card *bear = flashIn("Test Xbear");
    EXPECT_TRUE(question().startsWith(QStringLiteral("Pay {G}, or"))) << question().toStdString();
    answer(0);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
    EXPECT_EQ(mana(players[0], 'G'), 1);
}

TEST_F(UnlessPricedFromCardTest, AHybridSymbolIsPaidWithEitherColour)
{
    addMana(players[0], 'U', 1);
    Server_Card *bear = flashIn("Test Hybbear");
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
    EXPECT_EQ(mana(players[0], 'U'), 0);
}

TEST_F(UnlessPricedFromCardTest, APhyrexianSymbolIsPaidWithItsColourAndNeverWithLife)
{
    const int life = lifeOf(players[0]);
    Server_Card *bear = flashIn("Test Phybear");
    answer(0);
    EXPECT_TRUE(question().contains(QStringLiteral("never pays life"))) << question().toStdString();
    addMana(players[0], 'G', 1);
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
    EXPECT_EQ(mana(players[0], 'G'), 0);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessPricedFromCardTest, ACardWithNoManaCostCantBePaidFor)
{
    addMana(players[0], 'G', 5);
    Server_Card *bear = flashIn("Test Freebear");
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing can be paid, so nothing is asked";
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    EXPECT_EQ(mana(players[0], 'G'), 5);
}

TEST_F(UnlessPricedFromCardTest, OnlyThePayerReadsTheCostOfACardStillInHand)
{
    flashIn("Test Bigbear");
    const auto shown = [this](bool toPayer) {
        ServerInfo_Prompt prompt;
        game->fillPrompt(&prompt, *game->getPendingResolve(), toPayer);
        return QString::fromStdString(prompt.ShortDebugString());
    };
    ASSERT_FALSE(question().isEmpty());
    EXPECT_TRUE(shown(true).contains(QStringLiteral("{1}{G}")));
    EXPECT_FALSE(shown(false).contains(QStringLiteral("{1}{G}"))) << shown(false).toStdString();
    answer(0); // the re-ask names the cost too
    ASSERT_FALSE(question().isEmpty());
    EXPECT_FALSE(shown(false).contains(QStringLiteral("{1}{G}"))) << shown(false).toStdString();
}

TEST_F(UnlessPricedFromCardTest, EveryoneReadsTheCostOfAPublicCard)
{
    ASSERT_EQ(regrow("Test Bigbear"), Response::RespOk);
    ASSERT_FALSE(question().isEmpty());
    ServerInfo_Prompt prompt;
    game->fillPrompt(&prompt, *game->getPendingResolve(), false);
    EXPECT_TRUE(QString::fromStdString(prompt.text()).contains(QStringLiteral("{3}{G}")));
}

TEST_F(UnlessPricedFromCardTest, ASplitCardOffTheStackStaysManual)
{
    addMana(players[0], 'C', 9);
    const int life = lifeOf(players[0]);
    EXPECT_NE(regrow("Test Fire // Test Ice"), Response::RespOk) << "two halves, two costs: not guessed";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life);
    EXPECT_EQ(mana(players[0], 'C'), 9);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(UnlessPricedFromCardTest, ThePermanentsOwnCostIsPaidFromItsShowingFace)
{
    Server_Card *bear = place(players[0], "Test Werebear", ZoneNames::TABLE);
    addMana(players[0], 'G', 3);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_TRUE(question().startsWith(QStringLiteral("Pay {1}{G}, or"))) << question().toStdString();
    answer(0);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
    EXPECT_EQ(mana(players[0], 'G'), 1);

    bear->setActiveFace("Test Wereback"); // CR 712.8e: the back face has no mana cost of its own
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    EXPECT_EQ(mana(players[0], 'G'), 1);
}

TEST_F(UnlessPricedFromCardTest, ARoomWithBothDoorsUnlockedOwesBothHalves)
{
    Server_Card *card = place(players[0], "Test Lobby // Test Cellar", ZoneNames::TABLE);
    card->setActiveFace("Test Lobby");
    card->setUnlockedDoors({"Test Lobby", "Test Cellar"});
    addMana(players[0], 'G', 6);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_TRUE(question().startsWith(QStringLiteral("Pay {1}{G}{2}{G}, or"))) << question().toStdString();
    answer(0);
    EXPECT_EQ(zoneOf(card), QString(ZoneNames::TABLE));
    EXPECT_EQ(mana(players[0], 'G'), 1);
}

TEST_F(UnlessPricedFromCardTest, APricedPermanentThatLeftDuringThePromptStillCostsWhatThePromptSaid)
{
    Server_Card *bear = place(players[0], "Test Werebear", ZoneNames::TABLE);
    addMana(players[0], 'G', 3);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_FALSE(question().isEmpty());
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::TABLE, ZoneNames::HAND), Response::RespOk);
    answer(0); // CR 608.2h: its cost is read as it last was; the payer said yes to {1}{G} and pays exactly that
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(mana(players[0], 'G'), 1);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::HAND)) << "the card that left is not sacrificed";
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(mana(players[0], 'G'), 3);
}

/// CR 707.2: a creature that enters as a copy has the copied creature's mana cost, though the card is still in hand
/// while the payer is asked.
TEST_F(UnlessPricedFromCardTest, ACreatureEnteringAsACopyOwesTheCopiedCost)
{
    place(players[1], "Test Bigbear", ZoneNames::TABLE);
    addMana(players[0], 'G', 2);
    addMana(players[0], 'U', 3);
    Server_Card *clone = flashIn("Test Clone"); // it copies the bear
    EXPECT_TRUE(question().startsWith(QStringLiteral("Pay {1}{G}, or"))) << question().toStdString();
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zoneOf(clone), QString(ZoneNames::TABLE));
    EXPECT_EQ(clone->getCopyOf(), QString("Test Bigbear"));
    EXPECT_EQ(mana(players[0], 'G') + mana(players[0], 'U'), 3);
    EXPECT_LT(mana(players[0], 'G'), 2) << "the green part is the bear's";

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(mana(players[0], 'G'), 2);
    EXPECT_EQ(mana(players[0], 'U'), 3);
    ASSERT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().first()->getCopyOf().isEmpty());
}

TEST_F(UnlessPricedFromCardTest, ACloneThatCopiesNothingOwesItsOwnCost)
{
    place(players[1], "Test Bigbear", ZoneNames::TABLE);
    place(players[0], "Test Clone", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Flash", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    answer(0); // the Clone
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    Command_PromptResponse nothing;
    nothing.set_prompt_id(game->getPendingResolve()->promptId);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(nothing, rc2, ges), Response::RespOk);
    EXPECT_TRUE(question().startsWith(QStringLiteral("Pay {1}{U}, or"))) << question().toStdString();
}

TEST_F(UnlessPricedFromCardTest, ACopyOfACreatureWithNoManaCostCantBePaidFor)
{
    place(players[1], "Test Freebear", ZoneNames::TABLE);
    addMana(players[0], 'U', 5);
    Server_Card *clone = flashIn("Test Clone");
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_EQ(zoneOf(clone), QString(ZoneNames::GRAVE));
    EXPECT_EQ(mana(players[0], 'U'), 5);
}

/// CR 702.145b: at night it enters with its night face up, which has no mana cost.
TEST_F(UnlessPricedFromCardTest, ADayboundCreatureEnteringAtNightCantBePaidFor)
{
    game->setDayTime(Server_Game::DayTime::Night);
    addMana(players[0], 'G', 5);
    Server_Card *bear = flashIn("Test Daybear");
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    EXPECT_EQ(mana(players[0], 'G'), 5);
}

/// {1}{2/W} less {2}: read as {1}{2} it is {1}, read as {1}{W} it is {W}. The server can't hold that choice.
TEST_F(UnlessPricedFromCardTest, AReductionATwobridSymbolCouldTakeStaysManual)
{
    addMana(players[0], 'C', 5);
    flashIn("Test Twobrid");
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_EQ(mana(players[0], 'C'), 5);
    EXPECT_EQ(countOnTable(players[0], "Test Twobrid"), 0) << "refused: nothing happened";
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

#define NEEDS_REAL_CARDS()                                                                                             \
    if (cardsFolder().isEmpty()) {                                                                                     \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(UnlessPricedFromCardTest, RealFlashIsPaidAndUndone)
{
    NEEDS_REAL_CARDS();
    addMana(players[0], 'G', 2);
    Server_Card *bear = flashIn("Test Bigbear", "Flash");
    EXPECT_TRUE(question().contains(QStringLiteral("{1}{G}"))) << question().toStdString();
    answer(0);
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
    EXPECT_EQ(mana(players[0], 'G'), 0);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(mana(players[0], 'G'), 2);
    EXPECT_EQ(countOnTable(players[0], "Test Bigbear"), 0);
}

TEST_F(UnlessPricedFromCardTest, RealFlashWithCloneOwesTheCopiedCost)
{
    NEEDS_REAL_CARDS();
    place(players[1], "Test Bigbear", ZoneNames::TABLE);
    addMana(players[0], 'G', 2);
    addMana(players[0], 'U', 3);
    Server_Card *clone = flashIn("Clone", "Flash"); // it copies the bear
    EXPECT_TRUE(question().startsWith(QStringLiteral("Pay {1}{G}, or"))) << question().toStdString();
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zoneOf(clone), QString(ZoneNames::TABLE));
    EXPECT_EQ(clone->getCopyOf(), QString("Test Bigbear"));
    EXPECT_EQ(mana(players[0], 'G') + mana(players[0], 'U'), 3);
    EXPECT_LT(mana(players[0], 'G'), 2) << "the green part is the bear's";

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(mana(players[0], 'G'), 2);
    EXPECT_EQ(mana(players[0], 'U'), 3);
    ASSERT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().first()->getCopyOf().isEmpty());
}

TEST_F(UnlessPricedFromCardTest, RealFlashWithReaperKingStaysManual)
{
    NEEDS_REAL_CARDS();
    addMana(players[0], 'C', 10);
    flashIn("Reaper King", "Flash");
    EXPECT_EQ(game->getPendingResolve(), nullptr) << question().toStdString();
    EXPECT_EQ(mana(players[0], 'C'), 10);
    EXPECT_EQ(countOnTable(players[0], "Reaper King"), 0);
}

/// Each player pays for their own creature, from their own pool.
TEST_F(UnlessPricedFromCardTest, RealTariffChargesEachPlayerForTheirOwnCreature)
{
    NEEDS_REAL_CARDS();
    place(players[0], "Test Bigbear", ZoneNames::TABLE);
    place(players[1], "Test Greenbear", ZoneNames::TABLE);
    addMana(players[0], 'G', 4);
    addMana(players[1], 'G', 4);
    Server_Card *spell = place(players[0], "Tariff", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    for (int guard = 0; guard < 8 && game->getPendingResolve(); ++guard) {
        answer(0); // the lone creature, then pay
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countOnTable(players[0], "Test Bigbear"), 1);
    EXPECT_EQ(countOnTable(players[1], "Test Greenbear"), 1);
    EXPECT_EQ(mana(players[0], 'G'), 0);
    EXPECT_EQ(mana(players[1], 'G'), 1);
}

/// Any other player may pay the spell's cost, the chosen X included, to counter it.
TEST_F(UnlessPricedFromCardTest, RealIceCaveCountersTheSpellForItsManaCost)
{
    NEEDS_REAL_CARDS();
    place(players[1], "Ice Cave", ZoneNames::TABLE);
    addMana(players[1], 'U', 4);
    Server_Card *spell = place(players[0], "Test Xinsight", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {spell}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    spell->setXPaid(2);
    ASSERT_EQ(offers(players[1]).size(), 1);
    ASSERT_EQ(resolveCmd(players[1], offers(players[1])[0]), Response::RespOk);
    EXPECT_TRUE(question().startsWith(QStringLiteral("Pay {2}{U} to"))) << question().toStdString();
    ASSERT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zoneOf(spell), QString(ZoneNames::GRAVE)) << "countered";
    EXPECT_EQ(mana(players[1], 'U'), 1);
}

/// The cardsfolder's unless costs priced from a card: a new one should be looked at, and added above.
TEST_F(UnlessPricedFromCardTest, TheListOfRealCardsIsComplete)
{
    NEEDS_REAL_CARDS();
    QStringList found;
    QDirIterator files(cardsFolder(), {"*.txt"}, QDir::Files, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        QFile file(files.next());
        ASSERT_TRUE(file.open(QIODevice::ReadOnly));
        const QByteArray text = file.readAll();
        if (text.contains("UnlessCost$ DefinedCost_") || text.contains("UnlessCost$ DefinedSACost_")) {
            found.append(QDir(cardsFolder()).relativeFilePath(file.fileName()));
        }
    }
    QStringList listed;
    for (const auto &[path, name] : kRealCards) {
        listed.append(QString::fromLatin1(path));
    }
    found.sort();
    listed.sort();
    EXPECT_EQ(found, listed);
}

} // namespace
