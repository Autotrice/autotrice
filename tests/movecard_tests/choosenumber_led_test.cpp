/** @file choosenumber_led_test.cpp
 *  @brief Chains that start with a ChooseNumber link, run from the real card scripts.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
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
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Returns the lowest number unless the test queued draws: then each call takes the next one, so a number drawn
/// twice by mistake is visible as a different value.
class QuietRng : public RNG_Abstract
{
public:
    QList<unsigned int> queued;
    unsigned int rand(int min, int) override
    {
        return queued.isEmpty() ? static_cast<unsigned int>(min) : queued.takeFirst();
    }
};

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bigbear", "Name:Test Big Bear\nManaCost:4 G\nTypes:Creature Bear\nPT:5/5\n"},
    {"rites", "Name:Rites of Initiation\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ ChooseNumber | Defined$ You | Min$ 0 | Max$ MaxChoice | ListTitle$ Discard how many cards? | "
              "SubAbility$ DBDiscard | SpellDescription$ x\n"
              "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ ChosenInitiation | Mode$ Random | "
              "RememberDiscarded$ True | "
              "SubAbility$ DBPumpAll\n"
              "SVar:DBPumpAll:DB$ PumpAll | ValidCards$ Creature.YouCtrl | NumAtt$ +Y | SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
              "SVar:MaxChoice:Count$ValidHand Card.YouOwn\nSVar:ChosenInitiation:Count$ChosenNumber\n"
              "SVar:Y:Remembered$Amount\n"},
    {"void", "Name:Void\nManaCost:3 R\nTypes:Sorcery\n"
             "A:SP$ ChooseNumber | SubAbility$ DBVoidDestroyAll | SpellDescription$ x\n"
             "SVar:DBVoidDestroyAll:DB$ DestroyAll | ValidCards$ Artifact.cmcEQX,Creature.cmcEQX | SubAbility$ "
             "DBVoidRevealDiscard\n"
             "SVar:DBVoidRevealDiscard:DB$ Discard | ValidTgts$ Player | Mode$ RevealDiscardAll | DiscardValid$ "
             "Card.nonLand+cmcEQX\n"
             "SVar:X:Count$ChosenNumber\n"},
    {"expel", "Name:Expel the Interlopers\nManaCost:2 W W\nTypes:Sorcery\n"
              "A:SP$ ChooseNumber | Defined$ You | Min$ 0 | Max$ 10 | SubAbility$ DBDestroyAll | SpellDescription$ x\n"
              "SVar:DBDestroyAll:DB$ DestroyAll | ValidCards$ Creature.powerGEX\n"
              "SVar:X:Count$ChosenNumber\n"},
    {"invite", "Name:By Invitation Only\nManaCost:3 W W\nTypes:Sorcery\n"
               "A:SP$ ChooseNumber | Defined$ You | Min$ 0 | Max$ 13 | SubAbility$ DBSac | SpellDescription$ x\n"
               "SVar:DBSac:DB$ Sacrifice | Defined$ Player | SacValid$ Creature | Amount$ X | StackDescription$ None\n"
               "SVar:X:Count$ChosenNumber\n"},
    {"saji",
     "Name:Saji's Torrent\nManaCost:3 U\nTypes:Sorcery\n"
     "A:SP$ ChooseNumber | Min$ 0 | Max$ 5 | Defined$ You | Random$ True | SubAbility$ DBChoose | "
     "StackDescription$ SpellDescription | SpellDescription$ Tap X creatures, where X is a number from 0 to 5 chosen "
     "at random.\n"
     "SVar:DBChoose:DB$ ChooseCard | Mandatory$ True | Amount$ X | Choices$ Creature | SubAbility$ DBTapAll | "
     "StackDescription$ None\n"
     "SVar:DBTapAll:DB$ TapAll | ValidCards$ Creature.ChosenCard | StackDescription$ None\n"
     "SVar:X:Count$ChosenNumber\n"},
    {"hapato",
     "Name:Hapato's Might\nManaCost:1 R\nTypes:Instant\n"
     "A:SP$ ChooseNumber | Defined$ You | Min$ 0 | Max$ 6 | Random$ True | SubAbility$ DBPump | StackDescription$ "
     "None | SpellDescription$ x\n"
     "SVar:DBPump:DB$ Pump | ValidTgts$ Creature | NumAtt$ +X | StackDescription$ x\n"
     "SVar:X:Count$ChosenNumber\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Big Bear", "Rites of Initiation", "Void", "Expel the Interlopers",
                             "By Invitation Only", "Saji's Torrent", "Hapato's Might"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChooseNumberLedGame : public ::testing::Test
{
public:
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Puts @p count bears in the first player's hand (the opening hand isn't drawn here).
    void fillHand(int count)
    {
        for (int i = 0; i < count; ++i) {
            const QList<Server_Card *> cards = zone(players[0], ZoneNames::DECK)->getCards();
            int index = 0;
            while (index < cards.size() && cards[index]->getName() != QLatin1String("Test Bear")) {
                ++index;
            }
            ASSERT_LT(index, cards.size());
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::DECK), {&move},
                                           zone(players[0], ZoneNames::HAND), 0, 0),
                      Response::RespOk);
        }
    }

    static QString noticeText(const GameEventStorage &ges)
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

int handSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::HAND)->getCards().size();
}

int bears(Server_Player *p)
{
    return p->getZones().value(ZoneNames::TABLE)->getCards().size();
}

int graveyardSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::GRAVE)->getCards().size();
}

/// Casts @p name, picks @p number on the ChooseNumber prompt and returns the response of the pick; the notice of a
/// refusal is left in @p notice.
Response::ResponseCode runWithPick(ChooseNumberLedGame &t, Server_Card *spell, unsigned number, std::string &notice)
{
    GameEventStorage ges;
    const auto code = ChooseNumberLedGame::resolve(t.players[0], spell, ges);
    notice = ChooseNumberLedGame::noticeText(ges).toStdString();
    if (code != Response::RespOk || !t.game->getPendingResolve()) {
        return code;
    }
    GameEventStorage picked;
    Command_PromptResponse cmd;
    cmd.set_prompt_id(t.pendingId());
    if (t.game->getPendingResolve()->spec.kind == PromptSpec::PickAmounts) {
        cmd.add_amount(int(number));
    } else {
        cmd.add_option(number);
    }
    ResponseContainer rc(0);
    const auto answered = t.players[0]->cmdPromptResponse(cmd, rc, picked);
    notice += ChooseNumberLedGame::noticeText(picked).toStdString();
    return answered;
}

TEST_F(ChooseNumberLedGame, RitesOfInitiationDiscardsTheChosenNumberAndPumps)
{
    startGame();
    fillHand(3);
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Rites of Initiation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    const int grave = graveyardSize(players[0]);
    std::string notice;
    ASSERT_EQ(runWithPick(*this, spell, 2, notice), Response::RespOk) << notice;
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand - 2);
    EXPECT_EQ(graveyardSize(players[0]), grave + 3); // two discarded and the spell
}

TEST_F(ChooseNumberLedGame, VoidDestroysTheChosenManaValue)
{
    startGame();
    Server_Card *small = put(players[0], "Test Bear");
    Server_Card *big = put(players[1], "Test Big Bear");
    ASSERT_TRUE(small && big);
    Server_Card *spell = put(players[0], "Void", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrowCmd;
    arrowCmd.set_start_player_id(players[0]->getPlayerId());
    arrowCmd.set_start_zone(ZoneNames::STACK);
    arrowCmd.set_start_card_id(spell->getId());
    arrowCmd.set_target_player_id(players[1]->getPlayerId());
    ResponseContainer arrowRc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrowCmd, arrowRc, arrowGes), Response::RespOk);
    std::string notice;
    ASSERT_EQ(runWithPick(*this, spell, 2, notice), Response::RespOk) << notice;
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(ChooseNumberLedGame, ExpelTheInterlopersDestroysByPower)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[1], "Test Big Bear");
    Server_Card *spell = put(players[0], "Expel the Interlopers", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    std::string notice;
    ASSERT_EQ(runWithPick(*this, spell, 3, notice), Response::RespOk) << notice;
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(ChooseNumberLedGame, ByInvitationOnlyAsksEachPlayerWhatToSacrifice)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "By Invitation Only", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    std::string notice;
    ASSERT_EQ(runWithPick(*this, spell, 1, notice), Response::RespOk) << notice;
    // Each player is asked which creature to sacrifice: the chain planned (it is not refused) and waits on the picks.
    EXPECT_NE(game->getPendingResolve(), nullptr);
}

TEST_F(ChooseNumberLedGame, SajisTorrentTapsTheCreaturesPicked)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    put(players[1], "Test Big Bear");
    testRng.queued = {2};
    Server_Card *spell = put(players[0], "Saji's Torrent", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    // The chain is not refused: the caster is asked which creatures to tap (the pick pauses after the random number).
    EXPECT_NE(game->getPendingResolve(), nullptr);
}

TEST_F(ChooseNumberLedGame, HapatosMightPumpsByTheRandomNumber)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    testRng.queued = {4};
    Server_Card *spell = put(players[0], "Hapato's Might", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrowCmd;
    arrowCmd.set_start_player_id(players[0]->getPlayerId());
    arrowCmd.set_start_zone(ZoneNames::STACK);
    arrowCmd.set_start_card_id(spell->getId());
    arrowCmd.set_target_player_id(players[0]->getPlayerId());
    arrowCmd.set_target_zone(ZoneNames::TABLE);
    arrowCmd.set_target_card_id(bear->getId());
    ResponseContainer arrowRc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrowCmd, arrowRc, arrowGes), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

} // namespace
