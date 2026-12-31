/** @file acting_player_defined_test.cpp
 *  @brief The player a `Defined$` names on Manifest, Cloak and PumpAll, resolved with three players: whose library the
 *         card comes from (#2984) and whose permanents are pumped (#2985). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_support_card_snapshot.h"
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

namespace
{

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_RevealCards::ext) &&
                event.GetExtension(Event_RevealCards::ext).zone_name() == ZoneNames::DECK) {
                revealedLibraries.append(event.player_id());
            }
        }
    }
    QList<int> revealedLibraries; ///< whose library each top card this player was shown is on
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
    {"librarythief", "Name:Test Library Thief\nManaCost:5 B\nTypes:Artifact\n"
                     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.Opponent | TriggerZones$ Battlefield | "
                     "Execute$ TrigManifest\n"
                     "SVar:TrigManifest:DB$ Manifest | Amount$ 1 | Defined$ ValidLibrary "
                     "Card.TopLibrary+ControlledBy TriggeredPlayer\n"},
    {"raidbanner",
     "Name:Test Raid Banner\nManaCost:2 B\nTypes:Artifact\n"
     "T:Mode$ DamageDoneOnce | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | CombatDamage$ True | "
     "TriggerZones$ Battlefield | Execute$ TrigManifest\n"
     "SVar:TrigManifest:DB$ Manifest | Amount$ 1 | Defined$ ValidLibrary "
     "Card.TopLibrary+ControlledBy TriggeredTarget | RememberManifested$ True | SubAbility$ DBPut\n"
     "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"veilbanner", "Name:Test Veil Banner\nManaCost:2 U\nTypes:Artifact\n"
                   "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Opponent | CombatDamage$ True | "
                   "TriggerZones$ Battlefield | Execute$ TrigCloak\n"
                   "SVar:TrigCloak:DB$ Cloak | Defined$ ValidLibrary Card.TopLibrary+OwnedBy TriggeredTarget\n"},
    {"longnap", "Name:Test Long Nap\nManaCost:2 U\nTypes:Sorcery\n"
                "A:SP$ TapAll | ValidTgts$ Player | ValidCards$ Creature | SubAbility$ DBPumpAll\n"
                "SVar:DBPumpAll:DB$ PumpAll | Defined$ Targeted | ValidCards$ Creature | KW$ HIDDEN This card doesn't "
                "untap during your next untap step. | Duration$ Permanent\n"},
    {"rally", "Name:Test Rival Rally\nManaCost:2 R\nTypes:Sorcery\n"
              "A:SP$ TapAll | ValidTgts$ Player | ValidCards$ Creature | SubAbility$ DBToken\n"
              "SVar:DBToken:DB$ Token | TokenScript$ g_1_1_saproling | TokenAmount$ 1 | TokenOwner$ You | SubAbility$ "
              "DBPumpAll\n"
              "SVar:DBPumpAll:DB$ PumpAll | Defined$ Targeted | ValidCards$ Creature | NumAtt$ +1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const auto &[path, text] : kScripts) {
        const QString name = QString::fromUtf8(text).section(QLatin1Char('\n'), 0, 0).mid(5);
        if (name != QLatin1String("Test Bear")) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ActingPlayerDefinedTest : public ::testing::Test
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
        server.library.addTokenScript("g_1_1_saproling", "Name:Saproling Token\nManaCost:no cost\nColors:green\n"
                                                         "Types:Creature Saproling\nPT:1/1\nOracle:\n");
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

    /// Player 0 casts @p name at player @p target and resolves it.
    void castAt(const QString &name, int target)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(players[target]->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    }

    static Server_Card *topOfLibrary(Server_Player *player)
    {
        return zone(player, ZoneNames::DECK)->getCards().first();
    }

    static QList<Server_Card *> faceDownOf(Server_Player *player)
    {
        QList<Server_Card *> out;
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getFaceDown()) {
                out.append(card);
            }
        }
        return out;
    }

    /// The one trigger offered on @p player's stack.
    static Server_Card *offer(Server_Player *player)
    {
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        EXPECT_EQ(stack.size(), 1);
        return stack.isEmpty() ? nullptr : stack.first();
    }

    /// Player 0 attacks player @p defender with a 2/2, unblocked, up to the combat damage.
    void hit(int defender)
    {
        game->setActivePhase(5); // declare attackers
        Server_Card *bear = put(players[0], "Test Bear");
        bear->setPT("2/2"); // the server only knows P/T from the client's card database
        ResponseContainer rc(0);
        Command_DeclareAttacker attack;
        attack.set_card_id(bear->getId());
        attack.set_defender_player_id(players[defender]->getPlayerId());
        attack.set_defender_card_id(-1);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(6); // declare blockers
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[defender]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        Command_DealCombatDamage damage;
        GameEventStorage dealt;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(damage, rc, dealt), Response::RespOk);
        dealt.sendToGame(game);
    }

    /// Resolves player 0's offered trigger, which takes the top card of player @p from's library: the card is face down
    /// under player 0's control, player @p from owns it, nobody else is touched, and undo puts it back on top.
    void expectPlayer0TakesTheTopCardOf(int from, bool cloaked, int counters)
    {
        Server_Card *top = topOfLibrary(players[from]);
        int decks[3];
        for (int i = 0; i < 3; ++i) {
            decks[i] = int(zone(players[i], ZoneNames::DECK)->getCards().size());
        }
        Server_Card *trigger = offer(players[0]);
        ASSERT_NE(trigger, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk);
        for (int i = 0; i < 3; ++i) {
            EXPECT_EQ(faceDownOf(players[i]).size(), i == 0 ? 1 : 0) << "player " << i;
            EXPECT_EQ(int(zone(players[i], ZoneNames::DECK)->getCards().size()), decks[i] - (i == from ? 1 : 0))
                << "player " << i;
        }
        ASSERT_EQ(faceDownOf(players[0]), QList<Server_Card *>{top});
        EXPECT_EQ(effectsupport::cardOwner(game, top, players[0]), players[from]);
        EXPECT_EQ(top->isCloaked(), cloaked);
        EXPECT_EQ(top->getCounter(top->counterIdForType("+1/+1")), counters);

        GameEventStorage undo;
        ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
        for (int i = 0; i < 3; ++i) {
            EXPECT_TRUE(faceDownOf(players[i]).isEmpty()) << "player " << i;
            EXPECT_EQ(int(zone(players[i], ZoneNames::DECK)->getCards().size()), decks[i]) << "player " << i;
        }
        EXPECT_EQ(topOfLibrary(players[from]), top);
    }
};

// #2984: "at the beginning of each opponent's upkeep, you manifest the top card of that player's library".
TEST_F(ActingPlayerDefinedTest, YouManifestTheTopCardOfTheUpkeepPlayersLibrary)
{
    startGame();
    put(players[0], "Test Library Thief");
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(1);
    expectPlayer0TakesTheTopCardOf(1, false, 0);
}

// #2984: "manifest the top card of that player's library", the player dealt combat damage; a later link reads the card.
TEST_F(ActingPlayerDefinedTest, YouManifestTheTopCardOfTheDamagedPlayersLibrary)
{
    startGame();
    put(players[0], "Test Raid Banner");
    hit(2);
    expectPlayer0TakesTheTopCardOf(2, false, 1);
}

// #2984: "cloak the top card of that player's library", written with OwnedBy.
TEST_F(ActingPlayerDefinedTest, YouCloakTheTopCardOfTheDamagedPlayersLibrary)
{
    startGame();
    put(players[0], "Test Veil Banner");
    hit(2);
    expectPlayer0TakesTheTopCardOf(2, true, 0);
}

// A player who may look at the top card of their library sees the next one after the manifest; the caster doesn't.
TEST_F(ActingPlayerDefinedTest, OnlyTheLibrarysPlayerSeesItsNextTopCard)
{
    startGame();
    put(players[0], "Test Library Thief");
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(1);
    zone(players[1], ZoneNames::DECK)->setAlwaysLookAtTopCard(true);
    for (auto *ui : uis) {
        ui->revealedLibraries.clear();
    }
    Server_Card *trigger = offer(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_TRUE(uis[0]->revealedLibraries.isEmpty());
    EXPECT_EQ(uis[1]->revealedLibraries, QList<int>{players[1]->getPlayerId()});
    EXPECT_TRUE(uis[2]->revealedLibraries.isEmpty());
}

// The top-of-library form is read only where the caster manifests that one card; everything else stays manual.
TEST_F(ActingPlayerDefinedTest, OtherTopOfLibraryFormsStayManual)
{
    const auto reasons = [](const QString &api, const QString &rest) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(
            QStringLiteral("DB$ %1 | Defined$ ValidLibrary Card.TopLibrary+ControlledBy TriggeredPlayer%2")
                .arg(api, rest)));
    };
    EXPECT_EQ(reasons("Manifest", ""), QStringList{});
    EXPECT_EQ(reasons("Cloak", " | Amount$ 1 | DefinedPlayer$ You"), QStringList{});
    EXPECT_FALSE(reasons("Manifest", " | Amount$ 2").isEmpty());
    EXPECT_FALSE(reasons("Manifest", " | DefinedPlayer$ Opponent").isEmpty());
    EXPECT_FALSE(reasons("Manifest", " | ValidTgts$ Player").isEmpty());
    EXPECT_FALSE(reasons("ManifestDread", "").isEmpty());
    EXPECT_FALSE(reasons("Draw", "").isEmpty());
}

// #2985: "tap all creatures target player controls. Those creatures don't untap during that player's next untap step."
TEST_F(ActingPlayerDefinedTest, OnlyTheTargetPlayersCreaturesSkipTheirUntapStep)
{
    startGame();
    Server_Card *bears[3];
    for (int i = 0; i < 3; ++i) {
        bears[i] = put(players[i], "Test Bear");
        bears[i]->setTapped(true);
    }
    castAt("Test Long Nap", 1);
    const auto untapAll = [this](int i) {
        GameEventStorage ges;
        players[i]->setCardAttrHelper(ges, players[i]->getPlayerId(), ZoneNames::TABLE, -1, AttrTapped, "0");
    };
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(bears[i]->getDoesntUntapOnce(), i == 1) << "player " << i;
        untapAll(i);
        EXPECT_EQ(bears[i]->getTapped(), i == 1) << "player " << i;
    }
    untapAll(1);
    EXPECT_FALSE(bears[1]->getTapped()) << "only the next untap step is skipped";
}

TEST_F(ActingPlayerDefinedTest, UndoTakesTheUntapMarkOffTheTargetPlayersCreatures)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[2], "Test Bear");
    castAt("Test Long Nap", 2);
    EXPECT_TRUE(theirs->getTapped());
    EXPECT_TRUE(theirs->getDoesntUntapOnce());
    EXPECT_FALSE(mine->getTapped());
    EXPECT_FALSE(mine->getDoesntUntap());
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_FALSE(theirs->getTapped());
    EXPECT_FALSE(theirs->getDoesntUntap());
}

// The same restriction for a plain buff, and for a token the caster makes earlier in the same resolve.
TEST_F(ActingPlayerDefinedTest, OnlyTheTargetPlayersCreaturesAreBuffed)
{
    startGame();
    for (Server_Player *player : players) {
        put(player, "Test Bear");
    }
    castAt("Test Rival Rally", 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2) << "the bear and the new token";
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().targetPlayerId, players[1]->getPlayerId());
}

// The graveyard keyword pumps are run by another handler, which reads no player.
TEST_F(ActingPlayerDefinedTest, AGraveyardPumpForThatPlayerStaysManual)
{
    for (const char *keyword : {"Flashback", "Harmonize"}) {
        const auto ability = rules::ScriptAbility::parse(
            QStringLiteral("DB$ PumpAll | Defined$ Targeted | ValidCards$ Instant | PumpZone$ Graveyard | KW$ %1")
                .arg(QLatin1String(keyword)));
        EXPECT_TRUE(rules::checkAbilityLink(ability, false, nullptr, {}, true).contains("param:PumpAll.Defined"))
            << keyword;
    }
}

} // namespace
