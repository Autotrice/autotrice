// t8-741: `nonCopiedSpell` (the negation of `copiedSpell`; The Heron Moon's exile trigger). Made-up scripts.
// `hasNonManaActivatedAbility` (Ravager Wurm) stays refused: it needs a new CardFacts field in valid_selector.h.

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_facts.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *script)
{
    const FaceSupport support = checkSupport(CardScript::parse(QString::fromUtf8(script)).faces[0]);
    QStringList why = support.vetoReasons;
    for (const AbilitySupport &a : support.abilities) {
        why += a.reasons;
    }
    return why;
}

} // namespace

TEST(T8741SelCardfactsTest, NonCopiedSpellNegatesCopiedSpell)
{
    const ValidSelector s = ValidSelector::parse(QStringLiteral("Card.OppOwn+!token+nonCopiedSpell"));
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(',').toStdString();
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.nonCopiedSpell")).matches(f), Match::Unknown);
    f.copiedSpellKnown = true;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.nonCopiedSpell")).matches(f), Match::Yes);
    f.copiedSpell = true;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.nonCopiedSpell")).matches(f), Match::No);
}

TEST(T8741SelCardfactsTest, NameListSemicolonIsAComma)
{
    const ChooseSpec spec = ChooseSpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ NameCard | Defined$ You | ChooseFromList$ Emrakul; the Promised End")),
        nullptr, nullptr);
    ASSERT_EQ(spec.options.size(), 1);
    EXPECT_EQ(spec.options.first(), QStringLiteral("Emrakul, the Promised End"));
}

// The Heron Moon's shape: a guarded "sacrifice this, remembering it", then a name and a copy gated on that memory.
#define TEST_MOON_SCRIPT(NAMES)                                                                                        \
    "Name:Test Moon\nManaCost:no cost\nTypes:Legendary Land\n"                                                         \
    "T:Mode$ ChangesZoneAll | ValidCards$ Card.OppOwn+!token+nonCopiedSpell | Destination$ Exile | "                   \
    "TriggerZones$ Battlefield | Execute$ TrigPutCounter | TriggerDescription$ x\n"                                    \
    "SVar:TrigPutCounter:DB$ PutCounter | CounterType$ RELEASE | Defined$ Self | CounterNum$ 1 | SubAbility$ DBSac\n"  \
    "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | RememberSacrificed$ True | ConditionPresent$ "                        \
    "Card.Self+counters_GE13_RELEASE | SubAbility$ DBNameCard\n"                                                       \
    "SVar:DBNameCard:DB$ NameCard | Defined$ You | ChooseFromList$ " NAMES                                             \
    " | ConditionDefined$ Remembered | ConditionPresent$ Card | SubAbility$ DBCast\n"                                  \
    "SVar:DBCast:DB$ Play | CopyFromChosenName$ True | Mandatory$ True | WithoutManaCost$ True | "                     \
    "ConditionDefined$ Remembered | ConditionPresent$ Card | SubAbility$ DBCleanup\n"                                  \
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearNamedCard$ True\n"

TEST(T8741SelCardfactsTest, NameAndCopyAfterAGuardedRememberingSacrificeAreSupported)
{
    const QStringList why = reasonsOf(TEST_MOON_SCRIPT("Test Titan; the End"));
    EXPECT_TRUE(why.isEmpty()) << why.join(',').toStdString();
}

// A list the player picks from would ask even when the step is skipped, so it stays manual.
TEST(T8741SelCardfactsTest, APickedNameAfterAGuardedRememberingSacrificeStaysManual)
{
    EXPECT_FALSE(reasonsOf(TEST_MOON_SCRIPT("Test Bear,Test Copy")).isEmpty());
}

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
                reasons.append(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
            }
        }
    }
    QStringList reasons; ///< the reasons the game logged, so a failed resolve says why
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"moon", TEST_MOON_SCRIPT("Test Titan; the End")},
    {"titan", "Name:Test Titan, the End\nManaCost:13\nTypes:Legendary Creature Eldrazi\nPT:13/13\n"},
    {"copy", "Name:Test Copy\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Names a card and stays; an unrelated SVar elsewhere on the card sacrifices it, which this chain never reaches.
    {"namer", "Name:Test Namer\nManaCost:no cost\nTypes:Legendary Land\n"
              "T:Mode$ ChangesZoneAll | ValidCards$ Card.OppOwn+!token+nonCopiedSpell | Destination$ Exile | "
              "TriggerZones$ Battlefield | Execute$ TrigName | TriggerDescription$ x\n"
              "SVar:TrigName:DB$ NameCard | Defined$ You | ChooseFromList$ Test Copy\n"
              "SVar:Unrelated:DB$ Sacrifice | SacValid$ Self\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Namer", "Test Copy", "Test Moon"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SelCardfactsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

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

    void startGame()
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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

    /// Moves the first card called @p name from the library to @p to without a command (so it offers nothing).
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0),
                          Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// The opponent's bear goes from hand to exile by a command; the offers it makes are left on the stack.
    void opponentBearExiled()
    {
        Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND);
        ASSERT_NE(bear, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[1]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(bear->getId());
        cmd->set_target_player_id(players[1]->getPlayerId());
        cmd->set_target_zone(ZoneNames::EXILE);
        cmd->set_x(0);
        cmd->set_y(0);
        ASSERT_EQ(send(players[1], command), Response::RespOk);
    }

    Server_Card *theOffer()
    {
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    Response::ResponseCode resolveOffer(Server_Card *offer)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(offer->getId());
        const Response::ResponseCode code = send(players[0], command);
        EXPECT_TRUE(code == Response::RespOk) << uis[0]->reasons.join(" | ").toStdString();
        return code;
    }

    Response::ResponseCode undo()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(players[0], command);
    }
};

} // namespace

TEST_F(SelCardfactsTest, AnUnrelatedSacrificeSVarDoesNotStopTheNameBeingKept)
{
    startGame();
    Server_Card *namer = put(players[0], QStringLiteral("Test Namer"), ZoneNames::TABLE);
    ASSERT_NE(namer, nullptr);
    opponentBearExiled();
    Server_Card *offer = theOffer();
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolveOffer(offer), Response::RespOk);
    EXPECT_EQ(namer->getChosenName(), QStringLiteral("Test Copy"));
    EXPECT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(namer->getChosenName(), QString());
}

TEST_F(SelCardfactsTest, TheThirteenthCounterSacrificesTheSourceAndCopiesTheNamedCard)
{
    startGame();
    Server_Card *moon = put(players[0], QStringLiteral("Test Moon"), ZoneNames::TABLE);
    ASSERT_NE(moon, nullptr);
    ASSERT_TRUE(moon->setCounterByType(QStringLiteral("RELEASE"), 12));
    opponentBearExiled();
    Server_Card *offer = theOffer();
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolveOffer(offer), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().first()->getName(), QStringLiteral("Test Titan, the End"));
    EXPECT_EQ(undo(), Response::RespOk) << uis[0]->reasons.join(" | ").toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(SelCardfactsTest, BelowThirteenCountersNothingIsSacrificedOrCopied)
{
    startGame();
    Server_Card *moon = put(players[0], QStringLiteral("Test Moon"), ZoneNames::TABLE);
    ASSERT_NE(moon, nullptr);
    opponentBearExiled();
    Server_Card *offer = theOffer();
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolveOffer(offer), Response::RespOk);
    EXPECT_EQ(moon->getCounter(moon->counterIdForType(QStringLiteral("RELEASE"))), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        EXPECT_NE(card->getName(), QStringLiteral("Test Titan, the End"));
    }
    EXPECT_EQ(undo(), Response::RespOk);
}
