/** @file repeat_each_player_counts_test.cpp
 *  @brief REPEAT-COUNTS: a RepeatEach over players whose amount counts the iteration player's own permanents or
 *         graveyard cards (`Count$Valid <sel>.RememberedPlayerCtrl`, `Count$ValidGraveyard ...`). Scripts are made-up
 *         cards in Forge syntax.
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
#include <QFileInfo>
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every movecard test links it).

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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // A plain (no pass) damage that reads a targeted player's drawn count resolves through amountOf, as before.
    {"drawn burn", "Name:Test Drawn Burn\nManaCost:R\nTypes:Sorcery\n"
                   "A:SP$ DealDamage | ValidTgts$ Player | NumDmg$ TargetedPlayer$CardsDrawn\n"},
    {"gem", "Name:Test Gem\nManaCost:1\nTypes:Artifact\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"creatures", "Name:Test Creatures\nManaCost:B\nTypes:Sorcery\n"
                  "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA\n"
                  "SVar:DBA:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X\nSVar:X:Count$Valid "
                  "Creature.RememberedPlayerCtrl\n"},
    {"graves", "Name:Test Graves\nManaCost:B\nTypes:Sorcery\n"
               "A:SP$ RepeatEach | RepeatPlayers$ Player.Opponent | RepeatSubAbility$ DBA\n"
               "SVar:DBA:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X\nSVar:X:Count$ValidGraveyard "
               "Creature.RememberedPlayerCtrl\n"},
    {"burn", "Name:Test Burn\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA | DamageMap$ True\n"
             "SVar:DBA:DB$ DealDamage | Defined$ Remembered | NumDmg$ X\nSVar:X:Count$Valid "
             "Land.nonBasic+RememberedPlayerCtrl,Creature.RememberedPlayerCtrl/Times.2\n"},
    {"less", "Name:Test Less\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA\n"
             "SVar:DBA:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X\nSVar:X:Count$Valid "
             "Creature.RememberedPlayerCtrl/Minus.2\n"},
    {"cull", "Name:Test Cull\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA\n"
             "SVar:DBA:DB$ Sacrifice | Defined$ Remembered | Amount$ X | SacValid$ Creature\nSVar:X:Count$Valid "
             "Creature.RememberedPlayerCtrl/HalfUp\n"},
    {"turn", "Name:Test Turn\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA\n"
             "SVar:DBA:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X\nSVar:X:Count$Valid "
             "Creature.LastTurnAttacker+RememberedPlayerCtrl\n"},
    {"wrath", "Name:Test Wrath\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ DestroyAll | ValidCards$ Creature | SubAbility$ DBRepeat\n"
              "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA\n"
              "SVar:DBA:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X\nSVar:X:Count$Valid "
              "Creature.RememberedPlayerCtrl\n"},
    {"gain", "Name:Test Gain\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ GainLife | Defined$ You | LifeAmount$ 5 | SubAbility$ DBRepeat\n"
             "SVar:DBRepeat:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA\n"
             "SVar:DBA:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X\nSVar:X:Count$Valid "
             "Creature.RememberedPlayerCtrl\n"},
    {"sac grave", "Name:Test Sac Grave\nManaCost:B\nTypes:Sorcery\n"
                  "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA\n"
                  "SVar:DBA:DB$ Sacrifice | Defined$ Remembered | Amount$ X | SacValid$ "
                  "Creature\nSVar:X:Count$ValidGraveyard Card.RememberedPlayerCtrl\n"},
    {"tithe", "Name:Test Tithe\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA\n"
              "SVar:DBA:DB$ Sacrifice | Defined$ You | Amount$ X | SacValid$ Creature\nSVar:X:Count$Valid "
              "Creature.RememberedPlayerCtrl\n"},
    {"owner loop", "Name:Test Owner Loop\nManaCost:B\nTypes:Sorcery\n"
                   "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA\n"
                   "SVar:DBA:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | "
                   "DefinedPlayer$ RememberedOwner | ChangeNum$ 1\n"},
    {"owner card", "Name:Test Owner Card\nManaCost:B\nTypes:Sorcery\n"
                   "A:SP$ RepeatEach | RepeatCards$ Creature.OppCtrl | RepeatSubAbility$ DBA\n"
                   "SVar:DBA:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | "
                   "DefinedPlayer$ RememberedOwner | Mandatory$ True | ChangeNum$ 1\n"},
    {"blim", "Name:Test Blim\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA\n"
             "SVar:DBA:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X\n"
             "SVar:X:Count$Valid Permanent.RememberedPlayerCtrl/Minus.Y\n"
             "SVar:Y:Count$Valid Permanent.RememberedPlayerCtrl+RememberedPlayerOwn\n"},
    {"ravager", "Name:Test Ravager\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA\n"
                "SVar:DBA:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X\n"
                "SVar:X:PlayerCountRemembered$LifeTotal/ThirdUp\n"},
    {"excruciator", "Name:Test Excruciator\nManaCost:B\nTypes:Sorcery\n"
                    "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA\n"
                    "SVar:DBA:DB$ Dig | DigNum$ X | ChangeNum$ All | Defined$ Player.IsRemembered | "
                    "DestinationZone$ Exile | ExileFaceDown$ True | NoReveal$ True | SkipReorder$ True\n"
                    "SVar:X:Count$ValidLibrary Card.RememberedPlayerCtrl/Minus.6\n"},
    // A spell with ascend whose loop, not its first link, is what runs with the city's blessing.
    {"hunger", "Name:Test Hunger\nManaCost:B\nTypes:Instant\nK:Ascend\n"
               "A:SP$ Sacrifice | SacValid$ Creature | Defined$ Player.Opponent | ConditionCheckSVar$ X | "
               "ConditionSVarCompare$ EQ0 | SubAbility$ DBLoop\n"
               "SVar:DBLoop:DB$ RepeatEach | RepeatPlayers$ Opponent | ConditionCheckSVar$ X | ConditionSVarCompare$ "
               "EQ1 | RepeatSubAbility$ DBSac\n"
               "SVar:DBSac:DB$ Sacrifice | Amount$ Y | SacValid$ Creature | Defined$ Remembered\n"
               "SVar:X:Count$Blessing.1.0\n"
               "SVar:Y:Count$Valid Creature.RememberedPlayerCtrl/HalfUp\n"},
    // Only the blessing runs the loop, so without it nothing at all is sacrificed.
    {"famine", "Name:Test Famine\nManaCost:B\nTypes:Instant\nK:Ascend\n"
               "A:SP$ RepeatEach | RepeatPlayers$ Opponent | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ1 | "
               "RepeatSubAbility$ DBSac\n"
               "SVar:DBSac:DB$ Sacrifice | Amount$ Y | SacValid$ Creature | Defined$ Remembered\n"
               "SVar:X:Count$Blessing.1.0\n"
               "SVar:Y:Count$Valid Creature.RememberedPlayerCtrl/HalfUp\n"},
    {"plain famine", "Name:Test Plain Famine\nManaCost:B\nTypes:Instant\n"
                     "A:SP$ RepeatEach | RepeatPlayers$ Opponent | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ1 "
                     "| RepeatSubAbility$ DBSac\n"
                     "SVar:DBSac:DB$ Sacrifice | Amount$ Y | SacValid$ Creature | Defined$ Remembered\n"
                     "SVar:X:Count$Blessing.1.0\n"
                     "SVar:Y:Count$Valid Creature.RememberedPlayerCtrl/HalfUp\n"},
    // A Repeat whose number of passes reads the blessing the spell itself gives.
    {"refrain", "Name:Test Refrain\nManaCost:B\nTypes:Instant\nK:Ascend\n"
                "A:SP$ Repeat | RepeatSubAbility$ DBGain | MaxRepeat$ X\n"
                "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
                "SVar:X:Count$Blessing.3.1\n"},
};

/// Real scripts, loaded when FORGE_CARDSFOLDER is set; the tests that play them skip without it.
const char *kRealScripts[] = {"v/vonas_hunger.txt", "z/zodiark_umbral_god.txt", "m/molten_psyche.txt"};

QString realScript(const char *file)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QString refusalReason(const GameEventStorage &ges)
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

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Creatures",  "Test Graves",     "Test Burn",     "Test Less",           "Test Cull",
          "Test Turn",       "Test Wrath",      "Test Gain",     "Test Sac Grave",      "Test Owner Loop",
          "Test Owner Card", "Test Blim",       "Test Ravager",  "Test Excruciator",    "Test Tithe",
          "Test Deep Pick",  "Test Deep Sift",  "Test Hunger",   "Test Famine",         "Test Plain Famine",
          "Test Refrain",    "Test Drawn Burn", "Vona's Hunger", "Zodiark, Umbral God", "Molten Psyche"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Unscripted Thing", "main");
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Gem", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RepeatEachPlayerCountsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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
        for (const char *file : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(QFileInfo(file).completeBaseName(), text);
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static QList<int> libraryIdsOf(Server_Player *player)
    {
        QList<int> ids;
        for (const Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            ids.append(card->getId());
        }
        return ids;
    }

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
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

    static int count(Server_Player *player, const char *zoneName)
    {
        return zone(player, zoneName)->getCards().size();
    }

    static int named(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name;
        }
        return n;
    }

    /// Puts @p spell on the first player's stack and resolves it.
    Response::ResponseCode cast(const QString &name)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        GameEventStorage ges;
        return resolve(players[0], spell, ges);
    }

    void putBears(int a, int b, int c)
    {
        const int n[3] = {a, b, c};
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < n[i]; ++j) {
                put(players[i], "Test Bear");
            }
        }
    }

    void expectBears(int a, int b, int c)
    {
        EXPECT_EQ(named(players[0], ZoneNames::TABLE, "Test Bear"), a);
        EXPECT_EQ(named(players[1], ZoneNames::TABLE, "Test Bear"), b);
        EXPECT_EQ(named(players[2], ZoneNames::TABLE, "Test Bear"), c);
    }

    /// Answers the pending question, which must be @p player's choice of @p picks cards, with its first options.
    void choose(int player, int picks)
    {
        const auto *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr) << "player " << player << " is not asked";
        EXPECT_EQ(pending->spec.responderId, players[player]->getPlayerId());
        EXPECT_EQ(pending->spec.min, picks);
        EXPECT_EQ(pending->spec.max, picks);
        GameCommand command;
        Command_PromptResponse &cmd = *command.MutableExtension(Command_PromptResponse::ext);
        cmd.set_prompt_id(pending->promptId);
        for (int i = 0; i < picks; ++i) {
            cmd.add_option(i);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[player]->processGameCommand(command, rc, ges), Response::RespOk);
    }

    /// Resolves @p card as a client's command does, which also offers what the resolve triggered.
    Response::ResponseCode resolveAndOffer(Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    }

    /// The first offered trigger on the first player's stack, or null.
    Server_Card *offer()
    {
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Casts @p name with ten permanents out: A ascends, B loses 2 of 3 bears, C its only one; undo returns both.
    void ascendingHunger(const QString &name)
    {
        putBears(1, 3, 1);
        for (int i = 0; i < 9; ++i) {
            put(players[0], "Forest");
        }
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        choose(1, 2);
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        expectBears(1, 1, 0);
        EXPECT_TRUE(game->hasCitysBlessing(players[0]->getPlayerId()));
        GameEventStorage undone;
        ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
        expectBears(1, 3, 1);
        EXPECT_FALSE(game->hasCitysBlessing(players[0]->getPlayerId()));
    }

    /// Leaves exactly @p n cards in @p player's hand, trading with the library or graveyard (no draw is recorded).
    static void setHand(Server_Player *player, int n)
    {
        while (count(player, ZoneNames::HAND) > n) {
            move(player, zone(player, ZoneNames::HAND)->getCards().first(), ZoneNames::HAND, ZoneNames::GRAVE);
        }
        while (count(player, ZoneNames::HAND) < n) {
            ASSERT_GT(count(player, ZoneNames::DECK), 0);
            CardToMove cardToMove;
            cardToMove.set_card_id(0);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardToMove}, zone(player, ZoneNames::HAND),
                                       0, 0),
                      Response::RespOk);
        }
    }

    /// Sets up a Molten Psyche cast: @p gems artifacts for the caster, hands 4/2/@p handC, B having drawn one card.
    Server_Card *psyche(int gems, int handC, int drawnByC = 0)
    {
        for (int i = 0; i < gems; ++i) {
            put(players[0], "Test Gem");
        }
        Server_Card *spell = put(players[0], "Molten Psyche", ZoneNames::STACK);
        GameEventStorage ges;
        EXPECT_EQ(players[1]->drawCards(ges, 1), Response::RespOk);
        if (drawnByC > 0) {
            EXPECT_EQ(players[2]->drawCards(ges, drawnByC), Response::RespOk);
        }
        setHand(players[0], 4);
        setHand(players[1], 2);
        setHand(players[2], handC);
        return spell;
    }

    void expectLife(int a, int b, int c)
    {
        EXPECT_EQ(players[0]->getLifeTotal(), a);
        EXPECT_EQ(players[1]->getLifeTotal(), b);
        EXPECT_EQ(players[2]->getLifeTotal(), c);
    }

    void setLife(int a, int b, int c)
    {
        GameEventStorage ges;
        players[0]->changeLife(a - players[0]->getLifeTotal(), ges);
        players[1]->changeLife(b - players[1]->getLifeTotal(), ges);
        players[2]->changeLife(c - players[2]->getLifeTotal(), ges);
    }

    /// Leaves @p keep cards in @p player's library, moving the rest to their graveyard.
    static void trimLibrary(Server_Player *player, int keep)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        ASSERT_GE(deck->getCards().size(), keep);
        while (deck->getCards().size() > keep) {
            CardToMove cardToMove;
            cardToMove.set_card_id(keep); // a hidden zone names a card by its index, not its id
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&cardToMove}, zone(player, ZoneNames::GRAVE), 0, 0),
                      Response::RespOk);
        }
    }
};

TEST_F(RepeatEachPlayerCountsTest, EachPlayerLosesLifeForTheirOwnCreatures)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    put(players[1], "Forest");
    put(players[2], "Forest");
    ASSERT_EQ(cast("Test Creatures"), Response::RespOk);
    expectLife(39, 38, 40);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    expectLife(40, 40, 40);
}

TEST_F(RepeatEachPlayerCountsTest, AStolenCreatureCountsForItsController)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    CardToMove stolen;
    stolen.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&stolen},
                                   zone(players[2], ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    ASSERT_EQ(count(players[2], ZoneNames::TABLE), 1);
    ASSERT_EQ(cast("Test Creatures"), Response::RespOk);
    expectLife(40, 40, 39);
}

TEST_F(RepeatEachPlayerCountsTest, GraveyardCountReadsThatPlayersGraveyard)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Forest", ZoneNames::GRAVE);
    put(players[2], "Test Bear"); // on the battlefield
    ASSERT_EQ(cast("Test Graves"), Response::RespOk);
    expectLife(40, 38, 40);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    expectLife(40, 40, 40);
}

TEST_F(RepeatEachPlayerCountsTest, DamageCountsEveryAlternativeAndAppliesTheSuffix)
{
    startGame();
    put(players[0], "Forest");
    put(players[1], "Test Bear");
    put(players[2], "Test Bear");
    put(players[2], "Test Bear");
    ASSERT_EQ(cast("Test Burn"), Response::RespOk);
    expectLife(40, 38, 36);
}

TEST_F(RepeatEachPlayerCountsTest, ANegativeAmountIsZero)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[1], "Test Bear");
    }
    put(players[2], "Test Bear");
    ASSERT_EQ(cast("Test Less"), Response::RespOk);
    expectLife(40, 39, 40);
}

// The math operand is itself a per-iteration count (Blim): controlled permanents minus owned ones reads
// the pass player as the targeted player, not the chain's remembered set.
TEST_F(RepeatEachPlayerCountsTest, AMathOperandThatIsItselfAPerIterationCountIsRead)
{
    startGame();
    put(players[2], "Test Bear");
    put(players[2], "Test Bear");
    Server_Card *stolen = put(players[0], "Test Bear");
    ASSERT_NE(stolen, nullptr);
    CardToMove move;
    move.set_card_id(stolen->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[2], ZoneNames::TABLE),
                                   0, 0),
              Response::RespOk);
    ASSERT_EQ(count(players[2], ZoneNames::TABLE), 3);
    ASSERT_EQ(cast("Test Blim"), Response::RespOk);
    expectLife(40, 40, 39); // 3 controlled - 2 owned
}

// A player stat is read for each pass and rounded a third up (Dire Fleet Ravager): 20 -> 13, 7 -> 4.
TEST_F(RepeatEachPlayerCountsTest, APlayerStatRoundedAThirdUpReadsEachPass)
{
    startGame();
    setLife(20, 7, 40);
    ASSERT_EQ(cast("Test Ravager"), Response::RespOk);
    expectLife(13, 4, 26);
}

// The library count reads the targeted player's library (Doomsday Excruciator): a 10-card library exiles 4.
// Only the caster's pass is read here.
TEST_F(RepeatEachPlayerCountsTest, ALibraryCountReadsThePassPlayer)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Excruciator", ZoneNames::STACK); // out of the trimmed library
    ASSERT_NE(spell, nullptr);
    trimLibrary(players[0], 10);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), 6);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 4);
}

// #2725: "all but the bottom six" looks at far more cards than the server offers for a choice, but nothing is chosen,
// so it runs on full libraries, and the undo puts every library back in its order.
TEST_F(RepeatEachPlayerCountsTest, AllButTheBottomSixIsExiledFromFullLibraries)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Excruciator", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    QList<int> before[3];
    for (int i = 0; i < 3; ++i) {
        ASSERT_GT(count(players[i], ZoneNames::DECK), 26);
        before[i] = libraryIdsOf(players[i]);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(libraryIdsOf(players[i]), before[i].mid(before[i].size() - 6)) << i;
        EXPECT_EQ(count(players[i], ZoneNames::EXILE), before[i].size() - 6) << i;
        for (const Server_Card *card : zone(players[i], ZoneNames::EXILE)->getCards()) {
            EXPECT_TRUE(card->getFaceDown());
        }
    }
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(libraryIdsOf(players[i]), before[i]) << i;
        EXPECT_EQ(count(players[i], ZoneNames::EXILE), 0) << i;
    }
}

TEST_F(RepeatEachPlayerCountsTest, ALibraryOfSixOrFewerKeepsEveryCard)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Excruciator", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    trimLibrary(players[0], 4);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), 4);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), 6);
}

// Past the cap a look that needs a choice (one card, or only some kinds) is still refused.
TEST_F(RepeatEachPlayerCountsTest, ADeepLookThatNeedsAChoiceStaysManual)
{
    startGame();
    for (const char *name : {"Test Deep Pick", "Test Deep Sift"}) {
        const int deck = count(players[0], ZoneNames::DECK);
        Server_Card *spell = put(players[0], name, ZoneNames::STACK); // taken out of the library
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk) << name;
        EXPECT_GE(count(players[0], ZoneNames::DECK), deck - 1) << name;
        EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0) << name;
        move(players[0], spell, ZoneNames::STACK, ZoneNames::GRAVE);
    }
}

TEST_F(RepeatEachPlayerCountsTest, AnUnknownCardMakesTheEffectManual)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[2], "Unscripted Thing");
    EXPECT_NE(cast("Test Creatures"), Response::RespOk) << "never counted as 0";
    expectLife(40, 40, 40);
}

TEST_F(RepeatEachPlayerCountsTest, AFaceDownCreatureCountsForItsController)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    bear->setFaceDown(true);
    ASSERT_EQ(cast("Test Creatures"), Response::RespOk) << "CR 708.2: a face-down permanent is a creature";
    expectLife(40, 39, 40);
}

TEST_F(RepeatEachPlayerCountsTest, ACountAnEarlierLinkMayChangeStaysManual)
{
    startGame();
    put(players[1], "Test Bear");
    EXPECT_NE(cast("Test Wrath"), Response::RespOk);
    expectLife(40, 40, 40);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 1) << "nothing ran";
}

TEST_F(RepeatEachPlayerCountsTest, AnEarlierLinkThatLeavesTheBoardAloneIsFine)
{
    startGame();
    put(players[1], "Test Bear");
    ASSERT_EQ(cast("Test Gain"), Response::RespOk);
    expectLife(45, 39, 40);
}

TEST_F(RepeatEachPlayerCountsTest, UnsupportedCountsStayManual)
{
    startGame();
    put(players[1], "Test Bear");
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    for (const char *name : {"Test Turn", "Test Sac Grave"}) {
        EXPECT_NE(cast(name), Response::RespOk) << name;
        expectLife(40, 40, 40);
        EXPECT_EQ(count(players[1], ZoneNames::TABLE), 1) << name;
    }
}

// #2916: the caster sacrifices for every player's creatures, so one pass may change the caster's own count for another.
TEST_F(RepeatEachPlayerCountsTest, ASacrificeByTheCasterForEachPlayersCreaturesStaysManual)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[i], "Test Bear");
    }
    // More than enough for the first pass, so it would have to ask which one.
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    EXPECT_NE(cast("Test Tithe"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::TABLE), i == 0 ? 3 : 1) << "nothing ran, player " << i;
    }
}

// T8-513: a Sacrifice whose amount counts the pass player's own creatures is planned for every pass (the passes
// act on different players, so one pass's sacrifice doesn't make the next pass's count stale).
TEST_F(RepeatEachPlayerCountsTest, ASacrificeShareOfEachPlayersCreaturesResolves)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[i], "Test Bear");
    }
    ASSERT_EQ(cast("Test Cull"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "one candidate for one sacrifice asks nothing";
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(count(players[i], ZoneNames::TABLE), 0) << "player " << i;
    }
}

// #2504: a player pass has no iteration card, so `DefinedPlayer$ RememberedOwner` names nothing: the form stays
// manual instead of reading an earlier link's cards.
TEST_F(RepeatEachPlayerCountsTest, RememberedOwnerInAPlayerLoopStaysManual)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    EXPECT_NE(cast("Test Owner Loop"), Response::RespOk);
    EXPECT_EQ(named(players[1], ZoneNames::GRAVE, "Test Bear"), 1) << "nothing ran";
}

// Over cards the iteration card is the remembered one: its owner's graveyard is the one searched, not the caster's.
TEST_F(RepeatEachPlayerCountsTest, RememberedOwnerInACardLoopIsTheIterationCardsOwner)
{
    startGame();
    put(players[1], "Test Bear");                   // the iteration card: B's creature
    put(players[1], "Test Bear", ZoneNames::GRAVE); // what the iteration card owner's graveyard read finds
    put(players[0], "Test Bear", ZoneNames::GRAVE); // the caster's, which is not the iteration card's
    const int bGrave = named(players[1], ZoneNames::GRAVE, "Test Bear");
    const int bHand = named(players[1], ZoneNames::HAND, "Test Bear");
    const int aGrave = named(players[0], ZoneNames::GRAVE, "Test Bear");
    ASSERT_EQ(cast("Test Owner Card"), Response::RespOk);
    EXPECT_EQ(named(players[1], ZoneNames::GRAVE, "Test Bear"), bGrave - 1);
    EXPECT_EQ(named(players[1], ZoneNames::HAND, "Test Bear"), bHand + 1);
    EXPECT_EQ(named(players[0], ZoneNames::GRAVE, "Test Bear"), aGrave) << "not the caster's graveyard";
}

// Vona's Hunger without the city's blessing: "each opponent sacrifices a creature", of their own choice, and the
// loop over the opponents' halves does not run.
TEST_F(RepeatEachPlayerCountsTest, VonasHungerWithNinePermanentsTakesOneCreatureFromEachOpponent)
{
    if (realScript(kRealScripts[0]).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    putBears(1, 3, 1);
    for (int i = 0; i < 8; ++i) {
        put(players[0], "Forest");
    }
    ASSERT_EQ(cast("Vona's Hunger"), Response::RespOk);
    choose(1, 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    expectBears(1, 2, 0);
    EXPECT_FALSE(game->hasCitysBlessing(players[0]->getPlayerId()));
}

// CR 702.131a: ascend on a spell gives the blessing as it resolves, before the rest of its text, so with ten
// permanents each opponent sacrifices half their creatures, rounded up, and not one more.
TEST_F(RepeatEachPlayerCountsTest, AnAscendingSpellsLoopReadsTheBlessingItGives)
{
    startGame();
    ascendingHunger("Test Hunger");
}

TEST_F(RepeatEachPlayerCountsTest, VonasHungerWithTenPermanentsAscendsAndTakesHalfRoundedUp)
{
    if (realScript(kRealScripts[0]).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    ascendingHunger("Vona's Hunger");
}

// Nine permanents are one short: no blessing, so the loop it gates sacrifices nothing.
TEST_F(RepeatEachPlayerCountsTest, AnAscendingSpellWithNinePermanentsSacrificesNothing)
{
    startGame();
    putBears(1, 3, 1);
    for (int i = 0; i < 8; ++i) {
        put(players[0], "Forest");
    }
    ASSERT_EQ(cast("Test Famine"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    expectBears(1, 3, 1);
    EXPECT_FALSE(game->hasCitysBlessing(players[0]->getPlayerId()));
}

// The same loop on a spell without ascend: ten permanents alone give no blessing.
TEST_F(RepeatEachPlayerCountsTest, ASpellWithoutAscendIsNotBlessedByTenPermanents)
{
    startGame();
    putBears(1, 3, 1);
    for (int i = 0; i < 9; ++i) {
        put(players[0], "Forest");
    }
    ASSERT_EQ(cast("Test Plain Famine"), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    expectBears(1, 3, 1);
    EXPECT_FALSE(game->hasCitysBlessing(players[0]->getPlayerId()));
}

// CR 702.131a: a Repeat's number of passes is read with the blessing the spell gives.
TEST_F(RepeatEachPlayerCountsTest, AnAscendingSpellsRepeatReadsTheBlessingItGives)
{
    startGame();
    for (int i = 0; i < 10; ++i) {
        put(players[0], "Forest");
    }
    Server_Card *spell = put(players[0], "Test Refrain", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    expectLife(43, 40, 40);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    expectLife(40, 40, 40);
    EXPECT_FALSE(game->hasCitysBlessing(players[0]->getPlayerId()));
}

// Zodiark: each player, the caster included, chooses half their non-God creatures rounded down (Zodiark is a God), in
// turn order, and each creature sacrificed puts a counter on it.
TEST_F(RepeatEachPlayerCountsTest, ZodiarkTakesHalfOfEachPlayersNonGodCreaturesAndGrows)
{
    if (realScript(kRealScripts[1]).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    putBears(2, 3, 1);
    Server_Card *spell = put(players[0], "Zodiark, Umbral God", ZoneNames::STACK);
    ASSERT_EQ(resolveAndOffer(spell), Response::RespOk);
    ASSERT_NE(offer(), nullptr) << "the enters trigger";
    ASSERT_EQ(resolveAndOffer(offer()), Response::RespOk);
    choose(0, 1);
    expectBears(2, 3, 1); // CR 101.4: nothing is sacrificed until every player has chosen
    choose(1, 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    expectBears(1, 2, 1);
    for (int i = 0; i < 2; ++i) {
        ASSERT_NE(offer(), nullptr) << "sacrifice " << i;
        ASSERT_EQ(resolveAndOffer(offer()), Response::RespOk);
    }
    EXPECT_EQ(offer(), nullptr);
    Server_Card *zodiark = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QStringLiteral("Zodiark, Umbral God")) {
            zodiark = card;
        }
    }
    ASSERT_NE(zodiark, nullptr);
    EXPECT_EQ(zodiark->getCounter(zodiark->counterIdForType(QStringLiteral("P1P1"))), 2);
}

TEST_F(RepeatEachPlayerCountsTest, AutomationOffAutomatesNothing)
{
    startGame(false, false);
    put(players[1], "Test Bear");
    cast("Test Creatures");
    expectLife(40, 40, 40);
}

} // namespace

// Molten Psyche: the damage reads the cards each opponent has drawn this turn, counting the draw this very pass made.
TEST_F(RepeatEachPlayerCountsTest, MoltenPsycheDamagesByTheHistoryPlusThePassDraw)
{
    if (realScript(kRealScripts[2]).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *spell = psyche(3, 1);
    const int handA = count(players[0], ZoneNames::HAND);
    const int libA = count(players[0], ZoneNames::DECK);
    const int libB = count(players[1], ZoneNames::DECK);
    const int libC = count(players[2], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalReason(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handA);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), 2);
    EXPECT_EQ(count(players[2], ZoneNames::HAND), 1);
    expectLife(40, 40 - (1 + 2), 40 - (0 + 1)); // each opponent reads their own count
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    expectLife(40, 40, 40);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handA);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), 2);
    EXPECT_EQ(count(players[2], ZoneNames::HAND), 1);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), libA);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), libB);
    EXPECT_EQ(count(players[2], ZoneNames::DECK), libC);
}

TEST_F(RepeatEachPlayerCountsTest, MoltenPsycheWithoutMetalcraftDamagesNobody)
{
    if (realScript(kRealScripts[2]).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *spell = psyche(2, 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalReason(ges).toStdString();
    expectLife(40, 40, 40);
}

TEST_F(RepeatEachPlayerCountsTest, MoltenPsycheOpponentWithEmptyHandAndLibraryDrawsAndTakesNothing)
{
    if (realScript(kRealScripts[2]).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *spell = psyche(3, 0);
    trimLibrary(players[2], 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    expectLife(40, 40 - 3, 40);
}

// A damage outside any pass that reads a drawn count is not the pass's business: it must not be refused as "no amount".
TEST_F(RepeatEachPlayerCountsTest, ADamageOutsideAnyPassReadingCardsDrawnIsNotRefusedAsUnreadable)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Drawn Burn", ZoneNames::STACK);
    GameEventStorage drawEvents;
    ASSERT_EQ(players[1]->drawCards(drawEvents, 2), Response::RespOk);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage arrowEvents;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalReason(ges).toStdString();
    expectLife(40, 38, 40);
}

// The shuffle puts the hand into the library before the draw, so a one-card library still yields the whole hand back.
TEST_F(RepeatEachPlayerCountsTest, MoltenPsycheOpponentWithAOneCardLibraryRedrawsItsShuffledHand)
{
    if (realScript(kRealScripts[2]).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *spell = psyche(3, 3);
    trimLibrary(players[2], 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalReason(ges).toStdString();
    expectLife(40, 40 - 3, 40 - 3);
}

// An empty library with a hand: the shuffle refills it and the draw is attempted and made, counting the cards drawn.
TEST_F(RepeatEachPlayerCountsTest, MoltenPsycheOpponentWithAnEmptyLibraryRedrawsItsHandAndCountsIt)
{
    if (realScript(kRealScripts[2]).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *spell = psyche(3, 2);
    trimLibrary(players[2], 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalReason(ges).toStdString();
    EXPECT_EQ(count(players[2], ZoneNames::HAND), 2);
    expectLife(40, 40 - 3, 40 - 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    expectLife(40, 40, 40);
    EXPECT_EQ(count(players[2], ZoneNames::HAND), 2);
    EXPECT_EQ(count(players[2], ZoneNames::DECK), 0);
}
