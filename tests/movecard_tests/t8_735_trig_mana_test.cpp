/** @file t8_735_trig_mana_test.cpp
 *  @brief T8-735: a `Static$ True` TapsForMana trigger that an `SP$ Effect` grants until end of turn (High Tide,
 * Bubbling Muck, Molten Tide) is a triggered mana ability, added by the mana path. Real Forge scripts
 * (FORGE_CARDSFOLDER; skipped when unset).
 *  @ingroup Tests
 */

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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/mana_ability.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

/// The real script of @p file ("h/high_tide.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("h/high_tide.txt").isEmpty()) {                                                                     \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

const char *kScripts[][2] = {
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"twin", "Name:Test Twin\nManaCost:U U\nTypes:Instant\n"
             "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell\n"},
    {"tider", "Name:Test Tider\nManaCost:2 U\nTypes:Creature Merfolk\nPT:2/2\nAlternateMode:Prepare\nALTERNATE\n\n"
              "Name:Test Surge\nManaCost:U\nTypes:Instant\nA:SP$ Effect | Triggers$ TrigTap\n"
              "SVar:TrigTap:Mode$ TapsForMana | ValidCard$ Island | Execute$ TrigMana | Static$ True\n"
              "SVar:TrigMana:DB$ Mana | Produced$ U | Defined$ TriggeredCardController\n"},
    {"mourner", "Name:Test Mourner\nManaCost:2 U\nTypes:Creature Spirit\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                "Execute$ DBEffect\n"
                "SVar:DBEffect:DB$ Effect | Triggers$ TrigTap\n"
                "SVar:TrigTap:Mode$ TapsForMana | ValidCard$ Island | Execute$ TrigMana | Static$ True\n"
                "SVar:TrigMana:DB$ Mana | Produced$ U | Defined$ TriggeredCardController\n"},
};

const char *kRealScripts[] = {"h/high_tide.txt", "b/bubbling_muck.txt", "p/pyre_rhymer_molten_tide.txt",
                              "c/chaos_moon.txt"};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"High Tide", "High Tide", "Bubbling Muck", "Pyre Rhymer", "Chaos Moon", "Test Twin",
                             "Test Tider", "Test Mourner"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Swamp", "main");
        deck.addCard("Island", "main");
        deck.addCard("Mountain", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// Every reason checkSupport reports for face @p index of the real script @p file.
QStringList supportReasons(const QString &file, int index = 0)
{
    const rules::CardScript script = rules::CardScript::parse(realScript(file));
    if (index >= script.faces.size()) {
        return {QStringLiteral("no such face")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces[index]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class TrigManaTest : public ::testing::Test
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
        for (const char *file : kRealScripts) {
            server.library.addScript(file, realScript(file));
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

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    /// Moves @p count cards from the library into @p player's hand; returns how many moved.
    static int drawToHand(Server_Player *player, int count)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        int moved = 0;
        for (int i = 0; i < count && deck && hand && !deck->getCards().isEmpty(); ++i) {
            CardToMove move;
            move.set_card_id(0);
            GameEventStorage ges;
            if (player->moveCard(ges, deck, {&move}, hand, 0, 0) != Response::RespOk) {
                break;
            }
            ++moved;
        }
        return moved;
    }

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    /// Casts @p name (as face @p face) onto the stack and resolves it for @p player.
    static Server_Card *cast(Server_Player *player, const QString &name, const QString &face = {})
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                Server_Card *spell = stack->getCards().last();
                if (!face.isEmpty()) {
                    spell->setActiveFace(face);
                }
                Command_ResolveCard cmd;
                cmd.set_card_id(spell->getId());
                ResponseContainer rc(0);
                resolveFromUnder(player, cmd.card_id(), ges);
                EXPECT_EQ(player->cmdResolveCard(cmd, rc, ges), Response::RespOk);
                return spell;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void resolve(Server_Player *player, const Server_Card *card)
    {
        ASSERT_NE(card, nullptr);
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        resolveFromUnder(player, cmd.card_id(), ges);
        ASSERT_EQ(player->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }

    /// Moves the first library card called @p name onto @p player's stack without resolving it.
    static Server_Card *toStack(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                const QList<Server_Card *> before = zone(player, ZoneNames::STACK)->getCards();
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone(player, ZoneNames::STACK), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, ZoneNames::STACK)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// The copy of a spell on @p player's stack, or null.
    static Server_Card *copyOnStack(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Casts the prepare spell of @p name (put onto the battlefield, prepared) and resolves the copy.
    static void castPreparedSpell(Server_Player *player, const QString &name)
    {
        Server_Card *permanent = put(player, name);
        ASSERT_NE(permanent, nullptr);
        permanent->setPrepared(true);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(permanent->getId());
        cmd->set_zone("table");
        cmd->set_cast_prepared(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        Server_Card *copy = copyOnStack(player);
        resolve(player, copy);
        ASSERT_EQ(copyOnStack(player), nullptr) << "a resolved copy ceases to exist";
    }

    /// Taps @p card for mana and returns what that added to its controller's pool counter @p colour.
    static int tapFor(Server_Player *player, const Server_Card *card, const QString &colour)
    {
        const int before = pool(player, colour);
        GameEventStorage ges;
        EXPECT_EQ(tap(player, card, ges).code, Response::RespOk);
        return pool(player, colour) - before;
    }
};

} // namespace

TEST(TrigManaSupport, EffectGrantedManaTriggersParseFully)
{
    NEED_SCRIPTS();
    EXPECT_EQ(supportReasons("h/high_tide.txt"), QStringList());
    EXPECT_EQ(supportReasons("c/chaos_moon.txt"), QStringList());
    EXPECT_EQ(supportReasons("b/bubbling_muck.txt"), QStringList());
    EXPECT_EQ(supportReasons("p/pyre_rhymer_molten_tide.txt", 1), QStringList());
}

// Its search used to be refused for ShareLandType$, which is read now (t8-701).
TEST(TrigManaSupport, MyriadLandscapeParsesFully)
{
    NEED_SCRIPTS();
    EXPECT_EQ(supportReasons("m/myriad_landscape.txt"), QStringList());
}

TEST(TrigManaSupport, FormsTheManaPathCannotRunStayRefused)
{
    const auto reasons = [](const QString &trigger, const QString &effect) {
        const rules::CardScript script = rules::CardScript::parse(
            QStringLiteral("Name:Test\nManaCost:U\nTypes:Instant\nA:SP$ Effect | Triggers$ Trig\n"
                           "SVar:Trig:Mode$ TapsForMana | %1 | Execute$ TrigMana | Static$ True\n"
                           "SVar:TrigMana:%2\n")
                .arg(trigger, effect));
        QStringList all;
        for (const rules::AbilitySupport &ability : rules::checkSupport(script.faces.first()).abilities) {
            all += ability.reasons;
        }
        return all;
    };
    const QString mana = QStringLiteral("DB$ Mana | Produced$ U | Defined$ TriggeredActivator");
    EXPECT_EQ(reasons("ValidCard$ Island", mana), QStringList());
    // The recipient is not provably the player who tapped.
    EXPECT_FALSE(reasons("ValidCard$ Island", "DB$ Mana | Produced$ U | Defined$ You").isEmpty());
    EXPECT_FALSE(reasons("ValidCard$ Island", "DB$ Mana | Produced$ U").isEmpty());
    // Reads the Effect's own memory, or a gate the server does not judge for an Effect.
    EXPECT_FALSE(reasons("ValidCard$ Card.IsRemembered", mana).isEmpty());
    EXPECT_FALSE(reasons("ValidCard$ Island | IsPresent$ Island.YouCtrl", mana).isEmpty());
    EXPECT_FALSE(reasons("ValidCard$ Island", mana + " | SubAbility$ X").isEmpty());
    // Nothing would spend a one-shot line after its tap.
    EXPECT_FALSE(reasons("ValidCard$ Island | OneOff$ True", mana).isEmpty());
}

TEST_F(TrigManaTest, HighTideAddsBlueForEveryPlayersIslandAndStacks)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *mine = put(players[0], "Island");
    Server_Card *other = put(players[0], "Island");
    Server_Card *theirs = put(players[1], "Island");
    Server_Card *swamp = put(players[0], "Swamp");

    ASSERT_NE(cast(players[0], "High Tide"), nullptr);
    EXPECT_EQ(tapFor(players[0], mine, "u"), 2);
    EXPECT_EQ(tapFor(players[1], theirs, "u"), 2); // ValidCard$ Island: any player's, to the player who tapped
    EXPECT_EQ(tapFor(players[0], swamp, "b"), 1);
    EXPECT_EQ(totalPool(players[0]), 3);

    ASSERT_NE(cast(players[0], "High Tide"), nullptr);
    EXPECT_EQ(tapFor(players[0], other, "u"), 3);
}

TEST_F(TrigManaTest, UndoingTheTapTakesTheBonusBack)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *island = put(players[0], "Island");
    ASSERT_NE(cast(players[0], "High Tide"), nullptr);
    EXPECT_EQ(tapFor(players[0], island, "u"), 2);
    GameEventStorage ges;
    ASSERT_EQ(undoMana(players[0], ges), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(island->getTapped());
}

TEST_F(TrigManaTest, UndoingTheResolveRemovesTheBonus)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *island = put(players[0], "Island");
    ASSERT_NE(cast(players[0], "High Tide"), nullptr);
    Command_UndoResolve cmd;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(cmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_EQ(tapFor(players[0], island, "u"), 1);
}

TEST_F(TrigManaTest, TheBonusEndsWithTheTurn)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *island = put(players[0], "Island");
    ASSERT_NE(cast(players[0], "High Tide"), nullptr);
    game->setActivePlayer(1);
    EXPECT_EQ(tapFor(players[0], island, "u"), 1);
}

TEST_F(TrigManaTest, BubblingMuckAddsBlackForEverySwamp)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *mine = put(players[0], "Swamp");
    Server_Card *theirs = put(players[1], "Swamp");
    ASSERT_NE(cast(players[0], "Bubbling Muck"), nullptr);
    EXPECT_EQ(tapFor(players[0], mine, "b"), 2);
    EXPECT_EQ(tapFor(players[1], theirs, "b"), 2);
}

TEST_F(TrigManaTest, MoltenTideAddsRedForYourMountainsOnly)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *mine = put(players[0], "Mountain");
    Server_Card *theirs = put(players[1], "Mountain");
    ASSERT_NE(cast(players[0], "Pyre Rhymer", "Molten Tide"), nullptr);
    EXPECT_EQ(tapFor(players[0], mine, "r"), 2);
    EXPECT_EQ(tapFor(players[1], theirs, "r"), 1); // Activator$ You
}

TEST_F(TrigManaTest, ACopiedHighTideStillAddsBlueAfterTheCopyIsGone)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *island = put(players[0], "Island");
    Server_Card *other = put(players[0], "Island");
    Server_Card *tide = toStack(players[0], "High Tide");
    Server_Card *twin = toStack(players[0], "Test Twin");
    ASSERT_NE(tide, nullptr);
    ASSERT_NE(twin, nullptr);
    GameCommand command;
    auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
    arrow->set_start_player_id(players[0]->getPlayerId());
    arrow->set_start_zone(ZoneNames::STACK);
    arrow->set_start_card_id(twin->getId());
    arrow->set_target_player_id(players[0]->getPlayerId());
    arrow->set_target_zone(ZoneNames::STACK);
    arrow->set_target_card_id(tide->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    resolve(players[0], twin);
    Server_Card *copy = copyOnStack(players[0]);
    resolve(players[0], copy);
    ASSERT_EQ(copyOnStack(players[0]), nullptr);
    EXPECT_EQ(tapFor(players[0], island, "u"), 2);
    resolve(players[0], tide);
    EXPECT_EQ(tapFor(players[0], other, "u"), 3);
}

TEST_F(TrigManaTest, APreparedHighTideStyleSpellAddsMana)
{
    startGame();
    Server_Card *island = put(players[0], "Island");
    castPreparedSpell(players[0], "Test Tider");
    EXPECT_EQ(tapFor(players[0], island, "u"), 2);
    GameEventStorage ges;
    ASSERT_EQ(undoMana(players[0], ges), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(island->getTapped());
}

TEST_F(TrigManaTest, MoltenTideCastThroughPrepareAddsRed)
{
    NEED_SCRIPTS();
    startGame();
    Server_Card *mountain = put(players[0], "Mountain");
    castPreparedSpell(players[0], "Pyre Rhymer");
    EXPECT_EQ(tapFor(players[0], mountain, "r"), 2);
}

// The source's own dies trigger makes the Effect (CR 113.7a): no card is held, only the face.
TEST_F(TrigManaTest, AnEffectWhoseSourceCardIsGoneStillAddsMana)
{
    startGame();
    Server_Card *island = put(players[0], "Island");
    Server_Card *mourner = put(players[0], "Test Mourner");
    ASSERT_NE(mourner, nullptr);
    GameCommand command;
    auto *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_zone(ZoneNames::TABLE);
    move->mutable_cards_to_move()->add_card()->set_card_id(mourner->getId());
    move->set_target_player_id(players[0]->getPlayerId());
    move->set_target_zone(ZoneNames::GRAVE);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    resolve(players[0], offer);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics().first().detachedSource);
    EXPECT_EQ(tapFor(players[0], island, "u"), 2);
}

/// Resolves Chaos Moon's upkeep trigger for @p player.
static void resolveUpkeepTrigger(Server_Game *game, Server_Player *player)
{
    game->setActivePhase(1);
    Server_Card *offer = nullptr;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        offer = card->isOfferedTrigger() ? card : offer;
    }
    ASSERT_NE(offer, nullptr);
    Command_ResolveCard cmd;
    cmd.set_card_id(offer->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(player->cmdResolveCard(cmd, rc, ges), Response::RespOk);
}

TEST_F(TrigManaTest, ChaosMoonAddsRedOnAnOddCount)
{
    NEED_SCRIPTS();
    startGame();
    put(players[0], "Chaos Moon");
    put(players[0], "Mountain");
    Server_Card *mountain = put(players[1], "Mountain");
    resolveUpkeepTrigger(game, players[0]);
    EXPECT_EQ(tapFor(players[1], mountain, "r"), 2);
}

TEST_F(TrigManaTest, ChaosMoonAddsNothingExtraOnAnEvenCount)
{
    NEED_SCRIPTS();
    startGame();
    put(players[0], "Chaos Moon");
    Server_Card *mountain = put(players[1], "Mountain");
    resolveUpkeepTrigger(game, players[0]);
    const int before = totalPool(players[1]);
    EXPECT_EQ(tapFor(players[1], mountain, "r"), 0);
    EXPECT_EQ(totalPool(players[1]) - before, 1) << "one colourless, nothing added on top";
}
