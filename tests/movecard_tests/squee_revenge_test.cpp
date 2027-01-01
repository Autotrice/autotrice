/** @file squee_revenge_test.cpp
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

#include <QByteArray>
#include <QDir>
#include <QFile>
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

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
    {"squee",
     "Name:Squee's Revenge\n"
     "ManaCost:1 U R\n"
     "Types:Sorcery\n"
     "A:SP$ ChooseNumber | SubAbility$ RepeatFlip | SpellDescription$ Choose a number. Flip a coin that many times or "
     "until you lose a flip, whichever comes first. If you win all the flips, draw two cards for each flip.\n"
     "# Repeat flip\n"
     "SVar:RepeatFlip:DB$ Repeat | RepeatSubAbility$ FlipAgain | ConditionCheckSVar$ TimesToFlip | "
     "ConditionSVarCompare$ GT0 | RepeatCheckSVar$ FlipsDone | RepeatSVarCompare$ LTTimesToFlip | SubAbility$ "
     "DrawIfWin\n"
     "SVar:FlipAgain:DB$ FlipCoin | WinSubAbility$ IncrementFlips | LoseSubAbility$ IncrementLoss\n"
     "SVar:IncrementFlips:DB$ StoreSVar | SVar$ FlipsDone | Type$ CountSVar | Expression$ FlipsDone/Plus.1\n"
     "SVar:IncrementLoss:DB$ StoreSVar | SVar$ Loss | Type$ CountSVar | Expression$ Loss/Plus.1 | SubAbility$ "
     "SetFlipsDone\n"
     "SVar:SetFlipsDone:DB$ StoreSVar | SVar$ FlipsDone | Type$ CountSVar | Expression$ TimesToFlip\n"
     "# Draw cards\n"
     "SVar:DrawIfWin:DB$ Draw | Defined$ You | NumCards$ CardsToDraw | ConditionCheckSVar$ Loss | "
     "ConditionSVarCompare$ EQ0\n"
     "SVar:TimesToFlip:Count$ChosenNumber\n"
     "SVar:FlipsDone:Number$0\n"
     "SVar:Loss:Number$0\n"
     "SVar:CardsToDraw:Count$ChosenNumber/Times.2\n"
     "AI:RemoveDeck:All\n"
     "Oracle:Choose a number. Flip a coin that many times or until you lose a flip, whichever comes first. If you win "
     "all the flips, draw two cards for each flip.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Squee's Revenge", "main");
    return deck.writeToString_Native().toStdString();
}

class SqueeGame : public ::testing::Test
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
        // Prefer the real Forge script so the test pins the actual card; the inline copy (the same text) is the
        // fallback where the cards folder isn't available.
        const QByteArray folder = qgetenv("FORGE_CARDSFOLDER");
        if (!folder.isEmpty()) {
            QFile file(QDir(QString::fromLocal8Bit(folder)).filePath("s/squees_revenge.txt"));
            if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
                server.library.addScript("squee", QString::fromUtf8(file.readAll()));
            }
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
Response::ResponseCode runWithPick(SqueeGame &t, Server_Card *spell, unsigned number, std::string &notice)
{
    GameEventStorage ges;
    const auto code = SqueeGame::resolve(t.players[0], spell, ges);
    notice = SqueeGame::noticeText(ges).toStdString();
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
    notice += SqueeGame::noticeText(picked).toStdString();
    return answered;
}

TEST_F(SqueeGame, WinningEveryFlipDrawsTwoCardsForEach)
{
    startGame();
    Server_Card *spell = put(players[0], "Squee's Revenge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    testRng.queued = {1, 1, 1};
    std::string notice;
    ASSERT_EQ(runWithPick(*this, spell, 3, notice), Response::RespOk) << notice;
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand + 6);
    EXPECT_TRUE(testRng.queued.isEmpty()); // three flips, no more
}

TEST_F(SqueeGame, LosingAFlipStopsTheFlipsAndDrawsNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Squee's Revenge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    testRng.queued = {1, 2, 1};
    std::string notice;
    ASSERT_EQ(runWithPick(*this, spell, 3, notice), Response::RespOk) << notice;
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(testRng.queued.size(), 1); // the third flip never happened
}

TEST_F(SqueeGame, UndoPutsTheDrawnCardsBack)
{
    startGame();
    Server_Card *spell = put(players[0], "Squee's Revenge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    testRng.queued = {1, 1};
    std::string notice;
    ASSERT_EQ(runWithPick(*this, spell, 2, notice), Response::RespOk) << notice;
    ASSERT_EQ(handSize(players[0]), hand + 4);
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(SqueeGame, PickingZeroFlipsNothingAndDrawsNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Squee's Revenge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    testRng.queued = {1, 1};
    std::string notice;
    ASSERT_EQ(runWithPick(*this, spell, 0, notice), Response::RespOk) << notice;
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(testRng.queued.size(), 2); // no flip happened
}

TEST_F(SqueeGame, LosingTheFirstFlipStopsTheFlipsAndDrawsNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Squee's Revenge", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = handSize(players[0]);
    testRng.queued = {2, 1, 1};
    std::string notice;
    ASSERT_EQ(runWithPick(*this, spell, 3, notice), Response::RespOk) << notice;
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(testRng.queued.size(), 2); // the later flips never happened
}

} // namespace
