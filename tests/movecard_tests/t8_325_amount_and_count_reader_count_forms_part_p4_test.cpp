/** @file t8_325_amount_and_count_reader_count_forms_part_p4_test.cpp
 *  @brief t8-325: `TriggerCountMax$Result`, the highest result of the roll a RolledDieOnce trigger saw
 *         (Farideh, Devil's Chosen).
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

#include <QDebug>
#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

RNG_Abstract *rng = nullptr; // this program is standalone, so it defines the server's dice source itself

namespace
{

/// The dice come out in this order; the last value repeats.
QList<int> gRolls{1};

class FixedRng : public RNG_Abstract
{
public:
    unsigned int rand(int, int) override
    {
        return static_cast<unsigned int>(gRolls.size() > 1 ? gRolls.takeFirst() : gRolls.first());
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

// The real Forge script, verbatim.
const char *kFarideh =
    "Name:Farideh, Devil's Chosen\n"
    "ManaCost:2 U R\n"
    "Types:Legendary Creature Tiefling Warlock\n"
    "PT:3/3\n"
    "T:Mode$ RolledDieOnce | TriggerZones$ Battlefield | ValidPlayer$ You | Execute$ TrigPump | TriggerDescription$ "
    "Dark One's Own Luck\n"
    "SVar:TrigPump:DB$ Pump | Defined$ Self | KW$ Flying & Menace | SubAbility$ DBDraw\n"
    "SVar:DBDraw:DB$ Draw | ConditionCheckSVar$ DiceResult | ConditionSVarCompare$ GE10\n"
    "SVar:DiceResult:TriggerCountMax$Result\n";

const char *kScripts[][2] = {
    {"farideh", kFarideh},
    {"roll20", "Name:Test Roll\nManaCost:R\nTypes:Sorcery\nA:SP$ RollDice | Sides$ 20\n"},
    {"roll2d20", "Name:Test Roll Two\nManaCost:R\nTypes:Sorcery\nA:SP$ RollDice | Sides$ 20 | Amount$ 2\n"},
    {"rollplus", "Name:Test Roll Plus\nManaCost:R\nTypes:Sorcery\nA:SP$ RollDice | Sides$ 20 | Modifier$ 2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Farideh, Devil's Chosen", "Test Roll", "Test Roll Two", "Test Roll Plus"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class FaridehTest : public ::testing::Test
{
public:
    FixedRng testRng;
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

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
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

} // namespace

/// Casts "Test Roll" for @p player with the die showing @p result and returns the count of offers each player holds.
static int handSize(Server_Player *player)
{
    return FaridehTest::zone(player, ZoneNames::HAND)->getCards().size();
}

/// Casts @p spell with the dice showing @p dice, then resolves Farideh's trigger; returns the cards drawn by it.
static int drawnByTrigger(FaridehTest &t, const QString &spell, const QList<int> &dice)
{
    gRolls = dice;
    Server_Card *card = FaridehTest::place(t.players[0], spell, ZoneNames::STACK);
    EXPECT_EQ(t.resolveCmd(t.players[0], card), Response::RespOk);
    const QList<Server_Card *> offered = FaridehTest::offers(t.players[0]);
    EXPECT_EQ(offered.size(), 1) << "one trigger for the whole roll";
    if (offered.size() != 1) {
        return -1;
    }
    const int before = handSize(t.players[0]);
    EXPECT_EQ(t.resolveCmd(t.players[0], offered.first()), Response::RespOk);
    return handSize(t.players[0]) - before;
}

TEST(FaridehScript, ParsesWithNoUnsupportedReason)
{
    const rules::FaceSupport support =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kFarideh)).faces[0]);
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(',').toStdString();
    ASSERT_FALSE(support.abilities.isEmpty());
    for (const auto &ability : support.abilities) {
        EXPECT_TRUE(ability.reasons.isEmpty()) << ability.reasons.join(',').toStdString();
    }
}

TEST(FaridehScript, HighestResultIsRefusedOutsideADieTrigger)
{
    const rules::FaceSupport support = rules::checkSupport(
        rules::CardScript::parse(QStringLiteral("Name:Probe\nManaCost:R\nTypes:Sorcery\nA:SP$ Draw | NumCards$ X\n"
                                                "SVar:X:TriggerCountMax$Result\n"))
            .faces[0]);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_FALSE(support.abilities.first().reasons.isEmpty());
}

TEST(FaridehScript, HighestResultIsRefusedOnAPerDieTrigger)
{
    const auto reasonsFor = [](const char *mode) {
        const rules::FaceSupport support = rules::checkSupport(
            rules::CardScript::parse(QStringLiteral("Name:Probe\nManaCost:R\nTypes:Creature\nPT:1/1\n"
                                                    "T:Mode$ %1 | TriggerZones$ Battlefield | ValidPlayer$ You | "
                                                    "Execute$ Go\nSVar:Go:DB$ Draw | NumCards$ X\n"
                                                    "SVar:X:TriggerCountMax$Result\n")
                                         .arg(QLatin1String(mode)))
                .faces[0]);
        QStringList reasons = support.vetoReasons;
        for (const auto &ability : support.abilities) {
            reasons += ability.reasons;
        }
        return reasons.join(',').toStdString();
    };
    EXPECT_EQ(reasonsFor("RolledDieOnce"), "");
    EXPECT_NE(reasonsFor("RolledDie"), "");
}

TEST_F(FaridehTest, ATenDrawsACardAndUndoPutsItBack)
{
    startGame();
    Server_Card *farideh = place(players[0], "Farideh, Devil's Chosen", ZoneNames::TABLE);
    const int hand = handSize(players[0]);
    EXPECT_EQ(drawnByTrigger(*this, "Test Roll", {10}), 1);
    EXPECT_TRUE(game->eotKeywordsOf(players[0]->getPlayerId(), farideh->getId()).contains("Flying"));

    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_FALSE(game->eotKeywordsOf(players[0]->getPlayerId(), farideh->getId()).contains("Flying"));
    ASSERT_EQ(offers(players[0]).size(), 1) << "the trigger is back on the stack";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand + 1) << "the offer still remembers the roll";
}

TEST_F(FaridehTest, ANineDrawsNothing)
{
    startGame();
    place(players[0], "Farideh, Devil's Chosen", ZoneNames::TABLE);
    EXPECT_EQ(drawnByTrigger(*this, "Test Roll", {9}), 0);
}

TEST_F(FaridehTest, TwoDiceAreJudgedByTheHighestNotTheTotal)
{
    startGame();
    place(players[0], "Farideh, Devil's Chosen", ZoneNames::TABLE);
    EXPECT_EQ(drawnByTrigger(*this, "Test Roll Two", {5, 6}), 0);
}

TEST_F(FaridehTest, OneHighDieOfTwoDraws)
{
    startGame();
    place(players[0], "Farideh, Devil's Chosen", ZoneNames::TABLE);
    EXPECT_EQ(drawnByTrigger(*this, "Test Roll Two", {3, 12}), 1);
}

TEST_F(FaridehTest, TheModifierIsPartOfTheResult)
{
    startGame();
    place(players[0], "Farideh, Devil's Chosen", ZoneNames::TABLE);
    EXPECT_EQ(drawnByTrigger(*this, "Test Roll Plus", {8}), 1);
}

/// The unsupported reasons of a real Forge script, or nothing when FORGE_CARDSFOLDER is unset.
static std::optional<QStringList> realReasons(const char *relative)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + '/' + QLatin1String(relative));
    if (folder.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    const rules::FaceSupport support =
        rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(file.readAll())).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const auto &ability : support.abilities) {
        reasons += ability.reasons;
    }
    qWarning().noquote() << relative << reasons.join(',');
    return reasons;
}

TEST(RealScripts, FaridehParsesFully)
{
    const auto reasons = realReasons("f/farideh_devils_chosen.txt");
    if (!reasons) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER unset";
    }
    EXPECT_TRUE(reasons->isEmpty()) << reasons->join(',').toStdString();
}

// Still manual: what blocks each of the slice's other cards today.
TEST(RealScripts, TheOtherSliceCardsStayManual)
{
    for (const char *path : {"f/firestorm.txt", "v/volo_itinerant_scholar.txt", "t/the_celestial_toymaker.txt",
                             "../tokenscripts/volos_journal.txt"}) {
        const auto reasons = realReasons(path);
        if (!reasons) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER unset";
        }
        EXPECT_FALSE(reasons->isEmpty()) << path;
    }
}
