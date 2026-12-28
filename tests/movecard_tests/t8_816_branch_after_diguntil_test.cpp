// t8-816: Part in Friendship: a DigUntil that remembers the card it found, a Branch that counts the remembered card
// (its mana value against the lands you control), the found card moved to the battlefield or hand, and the imprinted
// rest put under the library. The parser test judges the real trigger; the server tests run a spell with the same
// chain.

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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
QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList all;
    for (const rules::AbilitySupport &ability : support.abilities) {
        all.append(ability.reasons);
    }
    return all;
}

const QString kFriendship = QStringLiteral(
    "Name:Test Friendship\nManaCost:4 G\nTypes:Enchantment\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.YouCtrl+!token | "
    "TriggerZones$ Battlefield | Execute$ TrigDigUntil | ActivationLimit$ 1\n"
    "SVar:TrigDigUntil:DB$ DigUntil | Valid$ Creature | NoMoveRevealed$ True | ImprintRevealed$ True | "
    "FoundDestination$ Library | FoundLibraryPosition$ 0 | RememberFound$ True | SubAbility$ DBBranch\n"
    "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | TrueSubAbility$ ToBattlefield | FalseSubAbility$ ToHand | "
    "SubAbility$ DBRestRandomOrder\n"
    "SVar:ToBattlefield:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Battlefield\n"
    "SVar:ToHand:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand\n"
    "SVar:DBRestRandomOrder:DB$ ChangeZoneAll | ChangeType$ Card.IsImprinted | Origin$ Library | Destination$ Library "
    "| "
    "LibraryPosition$ -1 | RandomOrder$ True | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n"
    "SVar:X:Remembered$Valid Card.cmcLEY\nSVar:Y:Count$Valid Land.YouCtrl\n");
} // namespace

TEST(T8_816BranchAfterDigUntil, TheTriggerWithTheBranchAndTheImprintedRestIsAccepted)
{
    EXPECT_TRUE(reasonsOf(kFriendship).isEmpty()) << "\nerror: " << reasonsOf(kFriendship).join(' ').toStdString();
}

TEST(T8_816BranchAfterDigUntil, ARestThatReadsAnythingButTheImprintedCardsStaysManual)
{
    QString other = kFriendship;
    other.replace(QStringLiteral("ChangeType$ Card.IsImprinted"), QStringLiteral("ChangeType$ Card"));
    EXPECT_FALSE(reasonsOf(other).isEmpty());
    QString elsewhere = kFriendship;
    elsewhere.replace(QStringLiteral("Destination$ Library | LibraryPosition"),
                      QStringLiteral("Destination$ Hand | LibraryPosition"));
    EXPECT_FALSE(reasonsOf(elsewhere).isEmpty());
}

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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"dig_test",
     "Name:Dig Test\nManaCost:2 G\nTypes:Sorcery\n"
     "A:SP$ DigUntil | Valid$ Creature | NoMoveRevealed$ True | ImprintRevealed$ True | FoundDestination$ Library | "
     "FoundLibraryPosition$ 0 | RememberFound$ True | SubAbility$ DBBranch\n"
     "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | TrueSubAbility$ ToBattlefield | FalseSubAbility$ ToHand | "
     "SubAbility$ DBRest\n"
     "SVar:ToBattlefield:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Battlefield\n"
     "SVar:ToHand:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand\n"
     "SVar:DBRest:DB$ ChangeZoneAll | ChangeType$ Card.IsImprinted | Origin$ Library | Destination$ Library | "
     "LibraryPosition$ -1 | RandomOrder$ True | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n"
     "SVar:X:Remembered$Valid Card.cmcLEY\nSVar:Y:Count$Valid Land.YouCtrl\n"},
    {"dig_keep",
     "Name:Dig Keep\nManaCost:2 G\nTypes:Sorcery\n"
     "A:SP$ DigUntil | Valid$ Creature | FoundDestination$ Library | FoundLibraryPosition$ 0 | "
     "RevealedDestination$ Library | RevealedLibraryPosition$ -1\n"},
    {"island", "Name:Test Island\nManaCost:no cost\nTypes:Basic Land Island\n"},
    {"small_bear", "Name:Small Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"big_bear", "Name:Big Bear\nManaCost:5 G\nTypes:Creature Bear\nPT:6/6\n"},
};

std::string makeDeck(const char *creature, const char *extra = nullptr)
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Dig Test", "main");
        if (extra) {
            deck.addCard(extra, "main");
        }
        deck.addCard("Test Island", "main");
        deck.addCard(creature, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DigBranchServerTest : public ::testing::Test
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

    const char *creature = "Small Bear";
    const char *extraCard = nullptr;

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
            cmd.set_deck(makeDeck(creature, extraCard));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), 0);
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(3); // main phase, for the sorceries
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        Server_CardZone *from = card->getZone();
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(
            from->getName() == ZoneNames::DECK ? int(from->getCards().indexOf(card)) : card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        ADD_FAILURE() << "the card did not move";
        return nullptr;
    }

    /// Moves the first card called @p name from @p player's library.
    static Server_Card *put(Server_Player *player, const QString &name, const char *toZone)
    {
        for (Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            if (card->getName() == name) {
                return move(player, card, toZone);
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in the library";
        return nullptr;
    }
};

std::string refusals(const GameEventStorage &ges)
{
    std::string out;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            out += event.GetExtension(Event_GameLogNotice::ext).reason();
        }
    }
    return out;
}

int count(Server_Player *player, const char *zone, const QString &name)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
        n += card->getName() == name;
    }
    return n;
}

class DigKeepTest : public DigBranchServerTest
{
protected:
    void SetUp() override
    {
        extraCard = "Dig Keep";
        DigBranchServerTest::SetUp();
    }
};

class BigBearTest : public DigBranchServerTest
{
protected:
    void SetUp() override
    {
        creature = "Big Bear";
        DigBranchServerTest::SetUp();
    }
};

/// Resolves a Dig Test with one land in play; the revealed rest goes to the library bottom.
void resolveDig(Server_Player *caster, Server_Card *spell, GameEventStorage &ges, Response::ResponseCode &code)
{
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ResponseContainer rc(0);
    code = caster->processGameCommand(command, rc, ges);
}

TEST_F(DigBranchServerTest, ACardAtOrUnderTheLandCountEntersTheBattlefieldAndTheRestGoesUnderTheLibrary)
{
    ASSERT_NE(put(players[0], "Test Island", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(players[0], "Test Island", ZoneNames::TABLE), nullptr);
    Server_Card *spell = put(players[0], "Dig Test", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int libraryBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    Response::ResponseCode code;
    resolveDig(players[0], spell, ges, code);
    ASSERT_EQ(code, Response::RespOk);
    EXPECT_EQ(refusals(ges).find("by hand"), std::string::npos) << refusals(ges);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Small Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Small Bear"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore - 1)
        << "\nlib " << libraryBefore << " " << zone(players[0], ZoneNames::DECK)->getCards().size();
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Small Bear"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore);
}

TEST_F(BigBearTest, ACardAboveTheLandCountGoesToHandAndNotBackUnderTheLibrary)
{
    ASSERT_NE(put(players[0], "Test Island", ZoneNames::TABLE), nullptr);
    Server_Card *spell = put(players[0], "Dig Test", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int libraryBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    Response::ResponseCode code;
    resolveDig(players[0], spell, ges, code);
    ASSERT_EQ(code, Response::RespOk);
    EXPECT_EQ(refusals(ges).find("by hand"), std::string::npos) << refusals(ges);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Big Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Big Bear"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore - 1)
        << "\nlib " << libraryBefore << " " << zone(players[0], ZoneNames::DECK)->getCards().size();
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Big Bear"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore);
}

// The found card stays in the library, so undo must look it up by id and not treat the id as a library position.
TEST_F(DigKeepTest, UndoOfADigThatLeavesTheFoundCardInTheLibraryWorks)
{
    Server_Card *spell = put(players[0], "Dig Keep", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int libraryBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    Response::ResponseCode code;
    resolveDig(players[0], spell, ges, code);
    ASSERT_EQ(code, Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore);
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    EXPECT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore);
}

} // namespace
