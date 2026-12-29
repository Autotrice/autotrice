/** @file t8_832_gameloss_replacement_body_test.cpp
 *  @brief t8-832: an Effect-held GameLoss replacement body (Nira, Stunning Reversal, Puresteel Angel): when a player
 *         would lose the game the body runs instead, the Effect is used up and undo puts it back.
 *         Real Forge scripts are checked for support (skipped without FORGE_CARDSFOLDER).
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/effects/replacement_body.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
QString forgeScript(const QString &name)
{
    const QString dir = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    if (dir.isEmpty()) {
        return {};
    }
    QFile file(dir + QLatin1Char('/') + name.at(0) + QLatin1Char('/') + name + QStringLiteral(".txt"));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // Stunning Reversal, made up under another name.
    {"reversal",
     "Name:Test Reversal\nManaCost:3 B\nTypes:Instant\n"
     "A:SP$ Effect | ReplacementEffects$ LoseReplace | SubAbility$ DBExile\n"
     "SVar:LoseReplace:Event$ GameLoss | ActiveZones$ Command | ValidPlayer$ You | ReplaceWith$ DrawSeven | "
     "Description$ x\n"
     "SVar:DrawSeven:DB$ Draw | NumCards$ 7 | SubAbility$ DBSetLife\n"
     "SVar:DBSetLife:DB$ SetLife | Defined$ You | LifeAmount$ 1 | SubAbility$ ExileEffect\n"
     "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
     "SVar:DBExile:DB$ ChangeZone | Defined$ Self | Origin$ Stack | Destination$ Exile\n"},
    // Puresteel Angel's emblem without the poison link: the graveyard goes into the library and life becomes 20.
    {"shuffler",
     "Name:Test Shuffler\nManaCost:B\nTypes:Instant\n"
     "A:SP$ Effect | ReplacementEffects$ LoseReplace | SubAbility$ DBExile\n"
     "SVar:LoseReplace:Event$ GameLoss | ActiveZones$ Command | ValidPlayer$ You | ReplaceWith$ DBSetLife | "
     "Description$ x\n"
     "SVar:DBSetLife:DB$ SetLife | Defined$ You | LifeAmount$ 20 | SubAbility$ DBShuffle\n"
     "SVar:DBShuffle:DB$ ChangeZoneAll | Defined$ You | ChangeType$ Card | Origin$ Graveyard | "
     "Destination$ Library | Shuffle$ True | SubAbility$ ExileEffect\n"
     "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
     "SVar:DBExile:DB$ ChangeZone | Defined$ Self | Origin$ Stack | Destination$ Exile\n"},
    {"doom", "Name:Test Doom\nManaCost:B\nTypes:Sorcery\nA:SP$ LosesGame | Defined$ You\n"},
    // t8-924: The Book of Exalted Deeds' grant, on a creature that animates itself.
    {"angel",
     "Name:Test Angel\nManaCost:W\nTypes:Creature Angel\nPT:2/2\n"
     "A:AB$ Animate | Cost$ 0 | Defined$ Self | Duration$ Permanent | Replacements$ DBYouCantLose,DBOppCantWin\n"
     "SVar:DBYouCantLose:Event$ GameLoss | ValidPlayer$ You | Layer$ CantHappen | Description$ x\n"
     "SVar:DBOppCantWin:Event$ GameWin | ValidPlayer$ Opponent | Layer$ CantHappen | Secondary$ True\n"},
    {"victory", "Name:Test Victory\nManaCost:W\nTypes:Sorcery\nA:SP$ WinsGame | Defined$ You\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Reversal", "Test Shuffler", "Test Doom", "Test Victory", "Test Angel"}) {
        deck.addCard(name, "main");
    }
    deck.addCard("Test Doom", "main"); // the t8-924 test casts it twice
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GameLossBodyTest : public ::testing::Test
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

    static int size(Server_Player *player, const char *name)
    {
        return static_cast<int>(zone(player, name)->getCards().size());
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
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

    /// The Effect held by @p player that carries replacement lines.
    int heldDrawReplacements(Server_Player *player) const
    {
        int held = 0;
        for (const auto &effect : game->getEffectStatics()) {
            if (effect.controllerId == player->getPlayerId() && !effect.replacements.isEmpty()) {
                ++held;
            }
        }
        return held;
    }

    static Event_PromptRequest promptOf(const GameEventStorage &ges)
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

    static Response::ResponseCode answer(Server_Player *player, const Event_PromptRequest &request, unsigned option)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(request.prompt().prompt_id());
        cmd.add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// The gap records written so far, as `code: detail`, for a failing expectation.
    QStringList gaps() const
    {
        QStringList out;
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
            out << gap.code + QStringLiteral(": ") + gap.detail;
        }
        return out;
    }

    /// The Effect held by @p player that carries a GameLoss replacement.
    int heldLossReplacements(Server_Player *player) const
    {
        return heldDrawReplacements(player);
    }

    void castReversal()
    {
        Server_Card *reversal = put(players[0], "Test Reversal", ZoneNames::STACK);
        ASSERT_NE(reversal, nullptr);
        GameEventStorage cast;
        ASSERT_EQ(resolve(players[0], reversal, cast), Response::RespOk)
            << gaps().join(QLatin1Char('\n')).toStdString();
        ASSERT_EQ(heldLossReplacements(players[0]), 1) << gaps().join(QLatin1Char('\n')).toStdString();
    }
};

TEST_F(GameLossBodyTest, TheNextLossDrawsSevenSetsLifeToOneAndRetiresTheEffect)
{
    startGame();
    castReversal();
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);

    GameEventStorage lose;
    ASSERT_EQ(resolve(players[0], doom, lose), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(promptOf(lose).prompt().prompt_id(), 0u) << "no concede is offered";
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 7);
    EXPECT_EQ(life(players[0]), 1);
    EXPECT_EQ(heldLossReplacements(players[0]), 0) << "the once-only Effect is used up";

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(heldLossReplacements(players[0]), 1) << "undo puts the Effect back";
}

TEST_F(GameLossBodyTest, TheGraveyardIsShuffledIntoTheLibraryAndLifeBecomesTwenty)
{
    startGame();
    Server_Card *shuffler = put(players[0], "Test Shuffler", ZoneNames::STACK);
    ASSERT_NE(shuffler, nullptr);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], shuffler, cast), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    ASSERT_EQ(heldLossReplacements(players[0]), 1) << gaps().join(QLatin1Char('\n')).toStdString();
    ASSERT_NE(put(players[0], "Forest", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(players[0], "Forest", ZoneNames::GRAVE), nullptr);
    const int graveBefore = size(players[0], ZoneNames::GRAVE);
    const int deckBefore = size(players[0], ZoneNames::DECK);
    ASSERT_GE(graveBefore, 2);
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);

    GameEventStorage lose;
    ASSERT_EQ(resolve(players[0], doom, lose), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(life(players[0]), 20);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore + graveBefore - 1)
        << "the graveyard (less the Doom that resolved) went in";
    EXPECT_EQ(heldLossReplacements(players[0]), 0);
}

TEST_F(GameLossBodyTest, AnotherPlayersLossIsNotReplaced)
{
    startGame();
    castReversal();
    EXPECT_EQ(heldLossReplacements(players[0]), 1);
    Server_Card *doom = put(players[1], "Test Doom", ZoneNames::STACK);
    GameEventStorage lose;
    ASSERT_EQ(resolve(players[1], doom, lose), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(heldLossReplacements(players[0]), 1) << "the Effect is for its controller only";
}

TEST_F(GameLossBodyTest, AnOpponentWinningIsNotReplacedByTheHeldLossBody)
{
    // CR 104.1 / 104.2b: "the next time you would lose the game" does not stop an opponent from winning.
    startGame();
    castReversal();
    const int handBefore = size(players[0], ZoneNames::HAND);
    Server_Card *victory = put(players[1], "Test Victory", ZoneNames::STACK);
    GameEventStorage win;
    ASSERT_EQ(resolve(players[1], victory, win), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore) << "the replacement body did not run";
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(heldLossReplacements(players[0]), 1) << "the Effect is not used up";
}

TEST_F(GameLossBodyTest, WithNoEffectTheLossStillOffersTheConcede)
{
    startGame();
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    GameEventStorage lose;
    ASSERT_EQ(resolve(players[0], doom, lose), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_NE(promptOf(lose).prompt().prompt_id(), 0u);
}

TEST_F(GameLossBodyTest, AnAnimateGrantedCantLoseShieldStopsLossAndOpponentWinsUntilItLeaves)
{
    startGame();
    Server_Card *angel = put(players[0], "Test Angel");
    ASSERT_NE(angel, nullptr);
    Command_ActivateAbility activate;
    activate.set_card_id(angel->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage act;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, act), Response::RespOk)
        << gaps().join(QLatin1Char('\n')).toStdString();
    ASSERT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    GameEventStorage ability;
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().last(), ability), Response::RespOk)
        << gaps().join(QLatin1Char('\n')).toStdString();

    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    GameEventStorage lose;
    ASSERT_EQ(resolve(players[0], doom, lose), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(promptOf(lose).prompt().prompt_id(), 0u) << "the controller can't lose";

    Server_Card *victory = put(players[1], "Test Victory", ZoneNames::STACK);
    GameEventStorage win;
    ASSERT_EQ(resolve(players[1], victory, win), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(promptOf(win).prompt().prompt_id(), 0u) << "an opponent can't win";

    // The Angel leaves the battlefield: the shield goes with it.
    GameEventStorage leave;
    Server_Card *onTable = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        onTable = card->getName() == QLatin1String("Test Angel") ? card : onTable;
    }
    ASSERT_NE(onTable, nullptr);
    CardToMove move;
    move.set_card_id(onTable->getId());
    ASSERT_EQ(players[0]->moveCard(leave, zone(players[0], ZoneNames::TABLE), {&move},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    Server_Card *doom2 = put(players[0], "Test Doom", ZoneNames::STACK);
    GameEventStorage lose2;
    ASSERT_EQ(resolve(players[0], doom2, lose2), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_NE(promptOf(lose2).prompt().prompt_id(), 0u) << "with the Angel gone the loss is offered again";
}

TEST_F(GameLossBodyTest, APhasedOutAngelNoLongerShieldsTheLoss)
{
    startGame();
    Server_Card *angel = put(players[0], "Test Angel");
    ASSERT_NE(angel, nullptr);
    Command_ActivateAbility activate;
    activate.set_card_id(angel->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage act;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, act), Response::RespOk)
        << gaps().join(QLatin1Char('\n')).toStdString();
    GameEventStorage ability;
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().last(), ability), Response::RespOk)
        << gaps().join(QLatin1Char('\n')).toStdString();

    // CR 702.26b: a phased-out permanent doesn't exist, so its granted shield does nothing.
    angel->setPhasedOut(true);
    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    GameEventStorage lose;
    ASSERT_EQ(resolve(players[0], doom, lose), Response::RespOk) << gaps().join(QLatin1Char('\n')).toStdString();
    EXPECT_NE(promptOf(lose).prompt().prompt_id(), 0u) << "a phased-out Angel can't shield the loss";
}

} // namespace

namespace
{
QStringList problemsOf(const QString &text)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList problems = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        if (!ability.supported) {
            problems.append(ability.source + QLatin1Char(' ') + ability.api + QLatin1Char(':') +
                            ability.reasons.join(QLatin1Char('|')));
        }
    }
    return problems;
}
} // namespace

TEST(T832GameLossBody, TheMadeUpReversalIsSupported)
{
    EXPECT_TRUE(problemsOf(QString::fromLatin1(kScripts[1][1])).isEmpty());
}

TEST(T832GameLossBody, TheCantLoseGrantPairIsSupportedAndOtherPairsAreNot)
{
    EXPECT_TRUE(problemsOf(QString::fromLatin1(kScripts[4][1])).isEmpty());
    QString text = QString::fromLatin1(kScripts[4][1]);
    text.replace(QStringLiteral("ValidPlayer$ Opponent"), QStringLiteral("ValidPlayer$ You"));
    EXPECT_FALSE(problemsOf(text).isEmpty());
    text = QString::fromLatin1(kScripts[4][1]);
    text.replace(QStringLiteral("Replacements$ DBYouCantLose,DBOppCantWin"),
                 QStringLiteral("Replacements$ DBYouCantLose"));
    EXPECT_FALSE(problemsOf(text).isEmpty());
}

TEST(T832GameLossBody, ABodyTheServerCannotRunStaysManual)
{
    // The body gains life: the loss planner runs only Draw, SetLife and ChangeZoneAll links.
    QString text = QString::fromLatin1(kScripts[1][1]);
    text.replace(QStringLiteral("DB$ SetLife | Defined$ You | LifeAmount$ 1"),
                 QStringLiteral("DB$ Mill | NumCards$ 1"));
    EXPECT_FALSE(problemsOf(text).isEmpty());
}

TEST(T832GameLossBody, ALineWithNoSelfExileTailStaysManual)
{
    QString text = QString::fromLatin1(kScripts[1][1]);
    text.replace(QStringLiteral("DBSetLife:DB$ SetLife | Defined$ You | LifeAmount$ 1 | SubAbility$ ExileEffect"),
                 QStringLiteral("DBSetLife:DB$ SetLife | Defined$ You | LifeAmount$ 1"));
    EXPECT_FALSE(problemsOf(text).isEmpty());
}

QStringList realCardProblems(const char *name)
{
    const QString text = forgeScript(QString::fromLatin1(name));
    return text.isEmpty() ? QStringList{QStringLiteral("no script")} : problemsOf(text);
}

TEST(T832GameLossBody, StunningReversalIsRead)
{
    if (forgeScript(QStringLiteral("stunning_reversal")).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_TRUE(realCardProblems("stunning_reversal").isEmpty());
}

TEST(T832GameLossBody, NiraHellkiteDuelistIsRead)
{
    if (forgeScript(QStringLiteral("nira_hellkite_duelist")).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_TRUE(realCardProblems("nira_hellkite_duelist").isEmpty());
}

TEST(T832GameLossBody, PuresteelAngelStaysManualForItsPoisonRemoval)
{
    // Its body also removes every poison counter: no link of the loss planner does that yet.
    if (forgeScript(QStringLiteral("puresteel_angel")).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_FALSE(realCardProblems("puresteel_angel").isEmpty());
}

TEST(T832GameLossBody, NefariousLichDamageReplacementWithALossLinkIsSupported)
{
    // t8-963: the gated graveyard exile and the loss that follows it are a damage replacement the server runs.
    const QString lich = QStringLiteral(
        "Name:Test Lich\nManaCost:3 B B\nTypes:Enchantment\n"
        "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ ExileCards\n"
        "SVar:ExileCards:DB$ ChangeZone | Hidden$ True | Mandatory$ True | ChangeType$ Card | ChangeNum$ X | "
        "DefinedPlayer$ ReplacedTarget | Origin$ Graveyard | Destination$ Exile | ConditionCheckSVar$ CheckYard | "
        "ConditionSVarCompare$ GEX | SubAbility$ DBLose | RememberChanged$ True\n"
        "SVar:DBLose:DB$ LosesGame | Defined$ You | ConditionCheckSVar$ CheckExile | ConditionSVarCompare$ LTX | "
        "SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "SVar:CheckYard:Count$ValidGraveyard Card.YouOwn\n"
        "SVar:CheckExile:Count$ValidExile Card.IsRemembered\n"
        "SVar:X:ReplaceCount$DamageAmount\n");
    EXPECT_TRUE(problemsOf(lich).isEmpty());
    // A loss with no gate is a different card: it stays manual.
    QString ungated = lich;
    ungated.replace(QStringLiteral(" | ConditionCheckSVar$ CheckExile | ConditionSVarCompare$ LTX"), QString());
    EXPECT_FALSE(problemsOf(ungated).isEmpty());
}
