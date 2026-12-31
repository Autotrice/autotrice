/** @file ludevic_cost_exile_test.cpp
 *  @brief Issue 4756 (CR 607.2a, 711.4): cards exiled by a cost paid on one face of a double-faced card are exiled with
 * the card, so the other face's `ExiledWithSource` readers find them. Uses the real Ludevic, Necrogenius // Olag script.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <utility>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Ludevic, Necrogenius // Olag, Ludevic's Hubris, as the cardsfolder has it.
    {"ludevic_necrogenius_olag_ludevics_hubris",
        "Name:Ludevic, Necrogenius\n"
        "ManaCost:U B\n"
        "Types:Legendary Creature Human Wizard\n"
        "PT:2/3\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigMill | TriggerDescription$ Whenever CARDNAME enters or attacks, mill a card.\n"
        "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigMill | Secondary$ True | TriggerDescription$ Whenever CARDNAME enters or attacks, mill a card.\n"
        "SVar:TrigMill:DB$ Mill | NumCards$ 1 | Defined$ You\n"
        "A:AB$ SetState | Cost$ XMin1 X U U B B ExileFromGrave<X/Creature/creature cards> | Defined$ Self | Mode$ Transform | SorcerySpeed$ True | SpellDescription$ Transform NICKNAME. X can't be zero. Activate only as a sorcery.\n"
        "SVar:X:Count$xPaid\n"
        "DeckHas:Ability$Mill|Counters\n"
        "DeckHints:Ability$Graveyard\n"
        "AlternateMode:DoubleFaced\n"
        "Oracle:Whenever Ludevic, Necrogenius enters or attacks, mill a card.\\n{X}{U}{U}{B}{B}, Exile X creature cards from your graveyard: Transform Ludevic. X can't be zero. Activate only as a sorcery.\n"
        "\n"
        "ALTERNATE\n"
        "\n"
        "Name:Olag, Ludevic's Hubris\n"
        "ManaCost:no cost\n"
        "Colors:blue,black\n"
        "Types:Legendary Creature Zombie\n"
        "PT:4/4\n"
        "R:Event$ Transform | ValidCard$ Card.Self | ReplaceWith$ Copy | Description$ As this creature transforms into CARDNAME, it becomes a copy of a creature card exiled with it, except its name is Olag, Ludevic's Hubris, it's 4/4, and it's a legendary blue and black Zombie in addition to its other colors and types. Put a number of +1/+1 counters on NICKNAME equal to the number of creature cards exiled with it.\n"
        "SVar:Copy:DB$ Clone | Choices$ Creature.ExiledWithSource | ChoiceZone$ Exile | NewName$ Olag, Ludevic's Hubris | SetPower$ 4 | SetToughness$ 4 | AddTypes$ Legendary & Zombie | AddColors$ Blue,Black | SubAbility$ DBPutCounter\n"
        "SVar:DBPutCounter:DB$ PutCounter | CounterNum$ Y | CounterType$ P1P1\n"
        "SVar:Y:Count$ValidExile Creature.ExiledWithSource\n"
        "Oracle:As this creature transforms into Olag, Ludevic's Hubris, it becomes a copy of a creature card exiled with it, except its name is Olag, Ludevic's Hubris, it's 4/4, and it's a legendary blue and black Zombie in addition to its other colors and types. Put a number of +1/+1 counters on Olag equal to the number of creature cards exiled with it.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Ludevic, Necrogenius"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LudevicCostExileTest : public ::testing::Test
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

    /// Activates ability @p index of @p source with pay_cost and returns the ability token now on the stack.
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

    static Response::ResponseCode pay(Server_Player *player, Server_Card *token, GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(token ? token->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdPayCost(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }
};

TEST_F(LudevicCostExileTest, TransformCostExilesAreExiledWithTheCardForTheBackFace)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ludevic = put(p, "Ludevic, Necrogenius");
    Server_Card *bear = put(p, "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(ludevic, nullptr);
    ASSERT_NE(bear, nullptr);
    for (const auto &[name, amount] : {std::pair<QString, int>{"u", 2}, {"b", 2}, {"w", 1}}) {
        for (Server_Counter *c : p->getCounters()) {
            if (c->getName() == name) {
                c->setCount(amount);
            }
        }
    }

    Command_ActivateAbility activateCmd;
    activateCmd.set_card_id(ludevic->getId());
    activateCmd.set_ability_index(0);
    activateCmd.set_x(1);
    ResponseContainer rcActivate(0);
    GameEventStorage activateEvents;
    ASSERT_EQ(p->cmdActivateAbility(activateCmd, rcActivate, activateEvents), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
        token = card;
    }
    ASSERT_NE(token, nullptr);

    Command_PayCost payCmd;
    payCmd.set_card_id(token->getId());
    payCmd.set_x(1);
    ResponseContainer rcPay(0);
    GameEventStorage payEvents;
    ASSERT_EQ(p->cmdPayCost(payCmd, rcPay, payEvents), Response::RespOk);
    if (auto *re = dynamic_cast<Response_PayCost *>(rcPay.getResponseExtension())) {
        for (const std::string &issue : re->issues()) {
            ADD_FAILURE() << issue;
        }
    }
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the cost asks which creature card to exile";
    GameEventStorage answerEvents;
    ASSERT_EQ(p->answerAltCostPay(*game->getPendingResolve(), {QStringLiteral("c%1").arg(bear->getId())}, answerEvents),
              Response::RespOk);
    ASSERT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 1);

    int recorded = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        recorded += entry.exiledWith && entry.sourceCardId == ludevic->getId() && entry.fromCost;
    }
    EXPECT_EQ(recorded, 1) << "Olag reads the cards exiled with it, so the front face's cost exile is recorded";
}

} // namespace
