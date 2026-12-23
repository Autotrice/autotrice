/** @file t8_475_targeted_player_words_and_count_over_all_test.cpp
 *  @brief t8-475: `Count$ValidAll` names every zone of the game (Cactus Preserve), `DefinedPlayer$ Targeted`
 *         is the Manifest link's own player targets (Kozilek, the Broken Reality), and a Play pool reads
 *         `Card.ControlledBy Player.targetedBy` (Kuroki, Thief of Talents). Made-up cards; the count reads a
 *         commander in the command zone, on the battlefield, in your hand and in your library.
 *  @ingroup Tests
 */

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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    // Cactus Preserve: X is the greatest mana value among your commanders, wherever they are.
    {"cmdland", "Name:Test Commander Land\nTypes:Land\n"
                "A:AB$ Animate | Cost$ 0 | Defined$ Self | Power$ X | Toughness$ X | Types$ Creature | "
                "SpellDescription$ Until end of turn, this becomes an X/X creature.\n"
                "SVar:X:Count$ValidAll Card.IsCommander+YouOwn$GreatestCardManaCost\n"},
    {"cmdthree", "Name:Test Commander Three\nManaCost:2 G\nTypes:Legendary Creature Bear\nPT:2/2\n"},
    {"cmdfive", "Name:Test Commander Five\nManaCost:4 G\nTypes:Legendary Creature Bear\nPT:2/2\n"},
    {"cmdseven", "Name:Test Commander Seven\nManaCost:6 G\nTypes:Legendary Creature Bear\nPT:2/2\n"},
    {"cmdhand", "Name:Test Commander Hand\nManaCost:1 G\nTypes:Legendary Creature Bear\nPT:2/2\n"},
    // Kuroki, Thief of Talents: the pool is the hand of the player this effect targeted.
    {"theirhand", "Name:Test Their Hand\nManaCost:2 U\nTypes:Sorcery\n"
                  "A:SP$ Play | ValidTgts$ Player.Opponent | Valid$ Card.ControlledBy Player.targetedBy | "
                  "ValidZone$ Hand | ValidSA$ Spell | WithoutManaCost$ True | Amount$ All\n"},
    {"three_drop", "Name:Test Three Drop\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"five_drop", "Name:Test Five Drop\nManaCost:4 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Commander Land", "Test Commander Three", "Test Commander Five",
                             "Test Commander Seven", "Test Commander Hand", "Test Their Hand", "Test Three Drop",
                             "Test Five Drop"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8475TargetedPlayerWordsAndCountOverAllTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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
                          .commanderRules = true,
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves @p card (anywhere) to @p to. A library card is addressed by position, another zone by card id.
    static Server_Card *moveTo(Server_Player *player, Server_Card *card, const char *to)
    {
        Server_CardZone *from = card->getZone();
        Server_CardZone *dest = zone(player, to);
        CardToMove move;
        move.set_card_id(from == zone(player, ZoneNames::DECK) ? from->getCards().indexOf(card) : card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, from, {&move}, dest, 0, 0), Response::RespOk);
        return dest->getCards().last();
    }

    /// The first card called @p name in the hand or library, moved to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            for (Server_Card *card : zone(player, from)->getCards()) {
                if (card->getName() == name) {
                    return moveTo(player, card, to);
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Like put(), but the card is marked a commander first (the command zone only takes commanders).
    static Server_Card *putCommander(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            for (Server_Card *card : zone(player, from)->getCards()) {
                if (card->getName() == name) {
                    card->setCommander(true);
                    return moveTo(player, card, to);
                }
            }
        }
        ADD_FAILURE() << "no commander " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// A spell on @p caster's stack aimed at @p target player, as a client draws it.
    static Response::ResponseCode aimAtPlayer(Server_Player *caster, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdCreateArrow(cmd, rc, ges);
    }

    /// Activates ability @p index of @p card and resolves the token it puts on the stack.
    Response::ResponseCode activateAndResolve(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage activated;
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, activated);
        if (code != Response::RespOk) {
            return code;
        }
        activated.sendToGame(game);
        Server_Card *token = zone(player, ZoneNames::STACK)->getCards().last();
        GameEventStorage resolved;
        return resolve(player, token, resolved);
    }

    void settle()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
        ges.sendToGame(game);
    }

    static bool inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (const Server_Card *c : zone(player, zoneName)->getCards()) {
            if (c->getName() == name) {
                return true;
            }
        }
        return false;
    }
};

// VALID-ALL: the greatest mana value among the commanders you own reads the battlefield, the command zone (both
// partners), your hand and your library, so the animated land is 7/7 (the partner in the command zone).
TEST_F(T8475TargetedPlayerWordsAndCountOverAllTest, ValidAllCountsCommandersInEveryZone)
{
    startGame();
    Server_Card *land = put(players[0], "Test Commander Land", ZoneNames::TABLE);
    ASSERT_NE(land, nullptr);
    ASSERT_NE(putCommander(players[0], "Test Commander Three", ZoneNames::TABLE), nullptr);
    ASSERT_NE(putCommander(players[0], "Test Commander Five", ZoneNames::COMMAND), nullptr);
    ASSERT_NE(putCommander(players[0], "Test Commander Seven", ZoneNames::COMMAND), nullptr);
    ASSERT_NE(putCommander(players[0], "Test Commander Hand", ZoneNames::HAND), nullptr);
    settle();
    ASSERT_EQ(activateAndResolve(players[0], land, 0), Response::RespOk);
    settle();
    EXPECT_EQ(land->getPT(), QStringLiteral("7/7"))
        << "the greatest mana value among the commanders you own in every zone";
}

// VALID-ALL trap: without a listed library the count is unknown, never a low count of the zones that are listed.
TEST_F(T8475TargetedPlayerWordsAndCountOverAllTest, ValidAllWithoutTheLibraryStaysUnknown)
{
    const rules::CountExpr expr =
        rules::CountExpr::parseAmount(QStringLiteral("Count$ValidAll Card.IsCommander+YouOwn$GreatestCardManaCost"), {});
    ASSERT_TRUE(expr.isSupported());
    rules::BoardView board;
    rules::CardFacts commander;
    commander.commanderKnown = true;
    commander.isCommander = true;
    commander.ownerKnown = true;
    commander.youOwn = true;
    commander.cmcKnown = true;
    commander.cmc = 4;
    board.commandZone = QList<rules::CardFacts>{commander};
    board.commandKnown = true;
    board.exileKnown = true;
    EXPECT_EQ(expr.evaluate(board), std::nullopt) << "the library was not listed";
    board.yourHand = QList<rules::CardFacts>{};
    board.yourLibrary = QList<rules::CardFacts>{commander};
    EXPECT_EQ(expr.evaluate(board), 4);
}

// MANIFEST-TARGETS: the target players of a Manifest link may name themselves as the manifesters
// (`DefinedPlayer$ Targeted`). Kozilek still needs the hand picker (`Choices$` / `ChoiceZone$`), which stays manual.
TEST_F(T8475TargetedPlayerWordsAndCountOverAllTest, ManifestDefinedPlayerTargetedIsAccepted)
{
    const rules::CardScript script = rules::CardScript::parse(
        "Name:Test Manifest Targets\nManaCost:5\nTypes:Sorcery\n"
        "A:SP$ Manifest | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2 | Amount$ 2 | RememberManifested$ True | "
        "DefinedPlayer$ Targeted\n");
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    ASSERT_FALSE(support.abilities.isEmpty());
    const QStringList reasons = support.abilities.first().reasons;
    EXPECT_FALSE(reasons.contains(QStringLiteral("targets:Manifest"))) << reasons.join(QLatin1Char(',')).toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:Manifest.DefinedPlayer")))
        << reasons.join(QLatin1Char(',')).toStdString();

    // The hand variant names the cards to manifest: the server has no hand picker, so it stays manual.
    const rules::CardScript fromHand = rules::CardScript::parse(
        "Name:Test Manifest Hand\nManaCost:5\nTypes:Sorcery\n"
        "A:SP$ Manifest | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2 | Amount$ 2 | Choices$ "
        "Card.TargetedPlayerOwn | ChoiceZone$ Hand | DefinedPlayer$ Targeted\n");
    const QStringList handReasons = rules::checkSupport(fromHand.faces.first()).abilities.first().reasons;
    EXPECT_TRUE(handReasons.contains(QStringLiteral("param:Manifest.Choices")))
        << handReasons.join(QLatin1Char(',')).toStdString();
}

// CONTROLLER-REFS: `Card.ControlledBy Player.targetedBy` is the hand of the player this effect targeted, so the
// caster casts a spell from that player's hand (Kuroki, Thief of Talents).
TEST_F(T8475TargetedPlayerWordsAndCountOverAllTest, ControlledByTargetedByCastsFromTheTargetedHand)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *them = players[1];
    while (!zone(them, ZoneNames::HAND)->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage ges;
        ASSERT_EQ(them->moveCard(ges, zone(them, ZoneNames::HAND), {&move}, zone(them, ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }
    ASSERT_NE(put(them, "Test Three Drop", ZoneNames::HAND), nullptr);
    ASSERT_NE(put(them, "Test Five Drop", ZoneNames::HAND), nullptr);
    Server_Card *spell = put(me, "Test Their Hand", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aimAtPlayer(me, spell, them), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, spell, ges), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::STACK, "Test Five Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(them, ZoneNames::HAND, "Test Three Drop"));
    EXPECT_TRUE(inZone(them, ZoneNames::HAND, "Test Five Drop"));
}

} // namespace
