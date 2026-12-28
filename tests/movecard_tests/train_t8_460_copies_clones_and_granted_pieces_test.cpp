/** @file t8_460_copies_clones_and_granted_pieces_test.cpp
 *  @brief t8-460: CopyPermanent `RemoveKeywords$` (Mirage Phalanx): the copy loses the named keywords, the removal
 *         lasts as long as the token, and undo takes the token and the removal back as one unit. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/player_spec.h>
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
    // A creature that copies itself: the token keeps the body but loses Flying and gains Haste.
    {"shaper", "Name:Test Shaper\nManaCost:1\nTypes:Creature Human\nPT:1/1\nK:Flying\n"
               "A:AB$ CopyPermanent | Cost$ 0 | Defined$ Self | RemoveKeywords$ Flying | AddKeywords$ Haste\n"},
    // A creature whose attack trigger copies itself attacking the player it attacked.
    {"raider",
     "Name:Test Raider\nManaCost:1 R\nTypes:Creature Goblin\nPT:2/2\n"
     "T:Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Player | ValidAttackers$ Creature.YouCtrl | "
     "Execute$ TrigCopy | TriggerZones$ Battlefield | TriggerDescription$ Copy an attacker.\n"
     "SVar:TrigCopy:DB$ CopyPermanent | Defined$ Self | TokenTapped$ True | TokenAttacking$ TriggeredAttackedTarget\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Shaper", "main");
        deck.addCard("Test Raider", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopiesRemoveKeywordsTest : public ::testing::Test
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

    /// Moves the first card called @p name from the hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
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

    static Server_Card *activate(Server_Player *player, const Server_Card *source, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        Server_Card *token = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            token = card;
        }
        return token;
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

    static int count(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }
};

// Parser: RemoveKeywords$ is read like AddKeywords$ on a CopyPermanent link, and a value that is no keyword stays
// manual.
TEST(CopiesRemoveKeywordsSpec, CopyPermanentReadsRemoveKeywords)
{
    const auto supported = [](const char *ability) {
        const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") +
                             QString::fromUtf8(ability) + QLatin1Char('\n');
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        return s.abilities.size() == 1 && s.abilities[0].supported;
    };
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Self | RemoveKeywords$ Soulbond & Haste"));
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Self | RemoveKeywords$ Ward:PayLife<2>"));
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Self | RemoveKeywords$ Flying, Haste"));
}

// Parser: `TokenAttacking$ TriggeredAttackedTarget` is read on a copy link, and the attacking-player selector
// accepts the trigger's attacked player.
TEST(CopiesRemoveKeywordsSpec, AttackingTriggeredTargetIsRead)
{
    const auto supported = [](const char *ability, const char *extra = "") {
        const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") +
                             QString::fromUtf8(ability) + QLatin1Char('\n') + QString::fromUtf8(extra);
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        return s.abilities.size() == 1 && s.abilities[0].supported;
    };
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Self | TokenAttacking$ TriggeredAttackedTarget"));
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Self | TokenAttacking$ Somebody"));
    const QString triggerText = QStringLiteral(
        "Name:Test\nManaCost:1\nTypes:Creature\nPT:1/1\n"
        "T:Mode$ AttackersDeclaredOneTarget | AttackedTarget$ Player | ValidAttackers$ Creature.YouCtrl | "
        "Execute$ TrigCopy | TriggerZones$ Battlefield | TriggerDescription$ Copy an attacker.\n"
        "SVar:TrigCopy:DB$ CopyPermanent | ValidTgts$ Creature.!token+attacking TriggeredAttackedTarget | "
        "SetPower$ 1 | SetToughness$ 1 | TokenTapped$ True | TokenAttacking$ TriggeredAttackedTarget\n");
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(triggerText).faces[0]);
    ASSERT_FALSE(s.abilities.isEmpty());
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(QLatin1Char(',')).toStdString();
    EXPECT_EQ(rules::PlayerSpec::parse(QStringLiteral("TriggeredAttackedTarget")).kind,
              rules::PlayerSpec::Kind::TriggeredDefendingPlayer);
    const rules::ValidSelector sel = rules::ValidSelector::parse(
        QStringLiteral("Creature.!token+attacking TriggeredAttackedTarget"), false, false, true);
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(QLatin1Char(',')).toStdString();
}

// A granted trigger whose Execute$ is the copy link is supported: the removal is part of the chain, not a blocker.
TEST(CopiesRemoveKeywordsSpec, GrantedTriggerExecutingTheCopyIsSupported)
{
    const QString text = QStringLiteral(
        "Name:Test\nManaCost:1\nTypes:Creature\n"
        "S:Mode$ Continuous | Affected$ Creature.Self | AddTrigger$ DiesTrigger\n"
        "SVar:DiesTrigger:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
        "TriggerZones$ Battlefield | Execute$ TrigCopy\n"
        "SVar:TrigCopy:DB$ CopyPermanent | Defined$ Self | RemoveKeywords$ Soulbond | AddKeywords$ Haste\n");
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    for (const QString &reason : s.vetoReasons) {
        EXPECT_FALSE(reason.contains(QLatin1String("CopyPermanent.RemoveKeywords")))
            << "the granted trigger's copy chain is judged: " << reason.toStdString();
    }
}

// The token loses the keywords for as long as it stays; undo removes the token and the loss as one unit.
TEST_F(CopiesRemoveKeywordsTest, CopyTokenLosesTheKeywordsAndUndoRemovesIt)
{
    startGame();
    Server_Card *shaper = put(players[0], "Test Shaper", ZoneNames::TABLE);
    ASSERT_NE(shaper, nullptr);
    const rules::CardScriptLibrary &library = server.library;
    ASSERT_TRUE(combatKeywordsOf(library, shaper).contains("Flying"));

    GameEventStorage activateEvents;
    Server_Card *spell = activate(players[0], shaper, 0, activateEvents);
    ASSERT_NE(spell, nullptr);
    GameEventStorage resolveEvents;
    ASSERT_EQ(resolve(players[0], spell, resolveEvents), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no prompt should pause the copy";
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Shaper"), 2);
    Server_Card *token = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card != shaper) {
            token = card;
        }
    }
    ASSERT_NE(token, nullptr);
    const QStringList keywords = combatKeywordsOf(library, token);
    EXPECT_FALSE(keywords.contains("Flying")) << "RemoveKeywords$ takes the copied keyword away";
    EXPECT_TRUE(keywords.contains("Haste")) << "AddKeywords$ still applies";

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Shaper"), 1);
    EXPECT_TRUE(combatKeywordsOf(library, shaper).contains("Flying"));
}

// `TokenAttacking$ TriggeredAttackedTarget`: the copy attacks the player the trigger saw attacked, not what the
// source attacks (the source is not attacking at all here).
TEST_F(CopiesRemoveKeywordsTest, TriggeredAttackedTargetTokenAttacksThatPlayer)
{
    startGame();
    game->setActivePhase(5); // declare attackers
    Server_Card *raider = put(players[0], "Test Raider", ZoneNames::TABLE);
    ASSERT_NE(raider, nullptr);
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(raider->getId());
        cmd.set_defender_player_id(players[1]->getPlayerId());
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr) << "the attack trigger is offered";
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(offer->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
    const CombatAttack *tokenAttack = nullptr;
    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        if (attack.attackerCardId != raider->getId()) {
            tokenAttack = &attack;
        }
    }
    ASSERT_NE(tokenAttack, nullptr) << "the copy joined the combat";
    EXPECT_EQ(tokenAttack->defenderPlayerId, players[1]->getPlayerId());
}

} // namespace
