/** @file t8_902_chosen_source_damage_redirect_test.cpp
 *  @brief Penance: ChooseSource picker and once-only source shield: Penance: ChooseSource picker and once-only source
 * shield Uses made-up scripts only.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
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
#include <libcockatrice/rules/script_support.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"guard", "Name:Test Guard\nManaCost:1 G\nTypes:Creature Guard\nPT:2/5\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // General's Regalia shape: the chosen source's damage to you goes to the creature the Effect remembers.
    {"regalia", "Name:Test Regalia\nManaCost:W\nTypes:Instant\n"
                "A:SP$ ChooseSource | Choices$ Card,Emblem | SubAbility$ DBEffect\n"
                "SVar:DBEffect:DB$ Effect | ValidTgts$ Creature.YouCtrl | ReplacementEffects$ GeneralDamage | "
                "ExileOnMoved$ Battlefield | RememberObjects$ Targeted | SubAbility$ DBCleanup\n"
                "SVar:GeneralDamage:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
                "ValidTarget$ You | DamageTarget$ Remembered | ReplaceWith$ GeneralDmg | Description$ x\n"
                "SVar:GeneralDmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card | "
                "SubAbility$ ExileEffect\n"
                "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 3 == 0 ? "Test Bear" : i % 3 == 1 ? "Test Bolt" : "Test Sentinel", "main");
    }
    deck.addCard("Test Regalia", "main");
    deck.addCard("Test Bolt", "main");
    deck.addCard("Test Guard", "main");
    return deck.writeToString_Native().toStdString();
}

class T8902Test : public ::testing::Test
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
};

Response::ResponseCode arrow(const Server_Card *spell, Server_ArrowTarget *target)
{
    Command_CreateArrow cmd;
    Server_Player *owner = qobject_cast<Server_Player *>(spell->getZone()->getPlayer());
    cmd.set_start_player_id(owner->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return owner->cmdCreateArrow(cmd, rc, ges);
}

Response::ResponseCode cardArrow(const Server_Card *spell, const Server_Card *target)
{
    Command_CreateArrow cmd;
    Server_Player *owner = qobject_cast<Server_Player *>(spell->getZone()->getPlayer());
    cmd.set_start_player_id(owner->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(ZoneNames::TABLE);
    cmd.set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return owner->cmdCreateArrow(cmd, rc, ges);
}

int life(Server_Player *player)
{
    return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
}

// The picker offers the permanents and spells that match; the answer is the option naming @p card.
Response::ResponseCode pick(Server_Game *game, Server_Player *chooser, const Server_Card *card, GameEventStorage &ges)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    const auto &options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].cardId == card->getId() && options[i].playerId == card->getZone()->getPlayer()->getPlayerId()) {
            cmd.add_option(unsigned(i));
        }
    }
    ResponseContainer rc(0);
    return chooser->cmdPromptResponse(cmd, rc, ges);
}

int partialNotices(const GameEventStorage &ges)
{
    int count = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
            ++count;
        }
    }
    return count;
}
} // namespace

TEST(T8902Support, RedirectShapesFromAChosenSourceParseSupported)
{
    const char *cards[] = {
        // Beacon of Destiny (redirect to the Effect's card)
        "Name:A\nManaCost:3 W\nTypes:Creature Human Cleric\nPT:1/3\n"
        "A:AB$ ChooseSource | Cost$ T | Choices$ Card,Emblem | SubAbility$ DBEffect | SpellDescription$ x\n"
        "SVar:DBEffect:DB$ Effect | ReplacementEffects$ SelflessDamage | Duration$ UntilHostLeavesPlayOrEOT | "
        "SubAbility$ DBCleanup | ConditionDefined$ ChosenCard | ConditionPresent$ Card,Emblem\n"
        "SVar:SelflessDamage:Event$ DamageDone | ValidTarget$ You | ValidSource$ "
        "Card.ChosenCardStrict,Emblem.ChosenCard "
        "| ReplaceWith$ SelflessDmg | DamageTarget$ EffectSource | Description$ x\n"
        "SVar:SelflessDmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ EffectSource | VarType$ Card | "
        "SubAbility$ ExileEffect\n"
        "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n",
        // Oracle's Attendants (redirect from a remembered creature to the Effect's card)
        "Name:B\nManaCost:5 W\nTypes:Creature Human Cleric\nPT:1/5\n"
        "A:AB$ ChooseSource | Cost$ T | Choices$ Card,Emblem | SubAbility$ DBEffect | SpellDescription$ x\n"
        "SVar:DBEffect:DB$ Effect | ValidTgts$ Creature | ReplacementEffects$ SelflessDamage | "
        "Duration$ UntilHostLeavesPlayOrEOT | RememberObjects$ Targeted | ExileOnMoved$ Battlefield | "
        "SubAbility$ DBCleanup | ConditionDefined$ ChosenCard | ConditionPresent$ Card,Emblem\n"
        "SVar:SelflessDamage:Event$ DamageDone | ValidTarget$ Creature.IsRemembered | "
        "ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | ReplaceWith$ SelflessDmg | "
        "DamageTarget$ EffectSource | Description$ x\n"
        "SVar:SelflessDmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ EffectSource | VarType$ Card\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n",
        // General's Regalia (redirect to the remembered target)
        "Name:C\nManaCost:3\nTypes:Artifact\n"
        "A:AB$ ChooseSource | Cost$ 3 | Choices$ Card,Emblem | SubAbility$ DBEffect | SpellDescription$ x\n"
        "SVar:DBEffect:DB$ Effect | ValidTgts$ Creature.YouCtrl | ReplacementEffects$ GeneralDamage | "
        "ExileOnMoved$ Battlefield | RememberObjects$ Targeted | SubAbility$ DBCleanup\n"
        "SVar:GeneralDamage:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
        "ValidTarget$ You | DamageTarget$ Remembered | ReplaceWith$ GeneralDmg | Description$ x\n"
        "SVar:GeneralDmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card | "
        "SubAbility$ ExileEffect\n"
        "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n",
    };
    for (const char *text : cards) {
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(text)).faces[0]);
        bool all = !s.vetoed && !s.abilities.isEmpty();
        QStringList why = s.vetoReasons;
        for (const rules::AbilitySupport &a : s.abilities) {
            all = all && a.supported;
            why.append(a.reasons);
        }
        if (!all) {
            std::cerr << "error: " << QString::fromUtf8(text).section('\n', 0, 0).toStdString() << " -> "
                      << why.join(", ").toStdString() << std::endl;
        }
        EXPECT_EQ((all ? QString() : QString::fromUtf8(text).section('\n', 0, 0) + ": " + why.join(", ")).toStdString(),
                  std::string());
    }
}

TEST_F(T8902Test, ChosenSourcesDamageGoesToTheRememberedCreatureOnlyOnce)
{
    startGame();
    Server_Card *guard = put(players[0], "Test Guard", ZoneNames::TABLE);
    Server_Card *chosenBolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *regalia = put(players[0], "Test Regalia", ZoneNames::STACK);
    ASSERT_TRUE(guard && chosenBolt && regalia);
    ASSERT_EQ(cardArrow(regalia, guard), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], regalia, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(pick(game, players[0], chosenBolt, done), Response::RespOk);

    // Damage from another source is unchanged.
    Server_Card *otherBolt = put(players[2], "Test Bolt", ZoneNames::STACK);
    ASSERT_TRUE(otherBolt);
    ASSERT_EQ(arrow(otherBolt, players[0]), Response::RespOk);
    GameEventStorage other;
    ASSERT_EQ(resolve(players[2], otherBolt, other), Response::RespOk);
    EXPECT_EQ(life(players[0]), 37);
    EXPECT_EQ(guard->getDamage(), 0);

    // The chosen source's damage to you is dealt to the creature instead.
    ASSERT_EQ(arrow(chosenBolt, players[0]), Response::RespOk);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[1], chosenBolt, g2), Response::RespOk);
    EXPECT_EQ(life(players[0]), 37);
    EXPECT_EQ(guard->getDamage(), 3);
}

// The Effect's own imprinted set is taken (Kor Chant's victim, Eye for an Eye's card), so the chosen source has nowhere
// to live: those shapes stay manual.
TEST(T8902Support, AnEffectThatAlreadyImprintsStaysManual)
{
    const char *text =
        "Name:D\nManaCost:W\nTypes:Instant\n"
        "A:SP$ ChooseSource | Choices$ Card,Emblem | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | ValidTgts$ Creature | ReplacementEffects$ R | ImprintCards$ Self | "
        "RememberObjects$ Targeted\n"
        "SVar:R:Event$ DamageDone | ValidTarget$ Creature.IsImprinted | "
        "ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | ReplaceWith$ B | DamageTarget$ Remembered\n"
        "SVar:B:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card\n";
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(text)).faces[0]);
    bool all = !s.vetoed;
    for (const rules::AbilitySupport &a : s.abilities) {
        all = all && a.supported;
    }
    EXPECT_FALSE(all);
}
