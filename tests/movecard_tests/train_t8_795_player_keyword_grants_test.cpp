/** @file train_t8_795_player_keyword_grants_test.cpp
 *  @brief A static `Affected$ You | AddKeyword$ Protection from everything` gives its controller protection from
 *         every source: no targeting and no damage, printed or held by an Effect. Other player keywords stay manual.
 *         Real Shock and Teferi's Reproach from FORGE_CARDSFOLDER plus made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_support_damage.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_cant_target.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// `RNG_Abstract *rng` is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bulwark", "Name:Test Bulwark\nManaCost:2\nTypes:Artifact\n"
                "S:Mode$ Continuous | Affected$ You | AddKeyword$ Protection from everything\n"},
    {"sigil", "Name:Test Sigil\nTypes:Emblem\n"},
    {"quake", "Name:Test Quake\nManaCost:2 R\nTypes:Sorcery\n"
              "A:SP$ DamageAll | ValidPlayers$ Player | NumDmg$ 2\n"},
};

/// The Forge cardsfolder: FORGE_CARDSFOLDER is the folder itself, or the Forge checkout root.
QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Shock", "Shock", "Test Bear", "Test Bulwark", "Test Sigil", "Test Quake", "Teferi's Reproach"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8P795PlayerKeywordGrants : public ::testing::Test
{
protected:
    LowestRng testRng;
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
        if (cardsFolder().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const char *rel : {"s/shock.txt", "t/teferis_reproach.txt"}) {
            QFile file(cardsFolder() + QStringLiteral("/") + QString::fromLatin1(rel));
            ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << rel;
            server.library.addScript(rel, QString::fromUtf8(file.readAll()));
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

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    Response::ResponseCode arrowAtPlayer(Server_Player *from, Server_Card *source, Server_Player *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        return send(from, command);
    }

    /// Puts a @p name spell of @p caster on its stack and points it at @p target (a card of players[1]).
    Server_Card *aim(Server_Player *caster, const QString &name, Server_Card *target)
    {
        Server_Card *spell = place(caster, name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (spell) {
            EXPECT_EQ(arrowCmd(caster, spell, players[1], target), Response::RespOk);
        }
        return spell;
    }

    int lifeOf(int index) const
    {
        return players[index]->getCounters().value(0)->getCount();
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

TEST(T8P795PlayerKeywordStatic, ProtectionFromEverythingOnYouIsRead)
{
    const rules::PlayerKeywordStatic spec = rules::PlayerKeywordStatic::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ You | AddKeyword$ Protection from everything")));
    EXPECT_TRUE(spec.supported());
    EXPECT_TRUE(spec.everything);
    EXPECT_FALSE(spec.hexproof);
}

TEST_F(T8P795PlayerKeywordGrants, PrintedProtectionStopsTargetingAndDamage)
{
    startGame();
    ASSERT_NE(place(players[1], "Test Bulwark", ZoneNames::TABLE), nullptr);
    Server_Card *shock = place(players[0], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    ASSERT_EQ(arrowAtPlayer(players[0], shock, players[1]), Response::RespOk);
    EXPECT_EQ(resolveCmd(players[0], shock), Response::RespContextError);
    const int life = lifeOf(1);
    const int other = lifeOf(2);
    Server_Card *quake = place(players[0], "Test Quake", ZoneNames::STACK);
    ASSERT_NE(quake, nullptr);
    ASSERT_EQ(resolveCmd(players[0], quake), Response::RespOk);
    EXPECT_EQ(lifeOf(1), life) << "CR 702.16e: the damage is prevented";
    EXPECT_EQ(lifeOf(2), other - 2);
}

// CR 702.16j: everything is every source, an emblem (no card) and a source the server can't name included.
TEST_F(T8P795PlayerKeywordGrants, ProtectionFromEverythingCoversEmblemsAndUnknownSources)
{
    startGame();
    ASSERT_NE(place(players[1], "Test Bulwark", ZoneNames::TABLE), nullptr);
    Server_Card *sigil = place(players[0], "Test Sigil", ZoneNames::TABLE);
    ASSERT_NE(sigil, nullptr);
    const int caster = players[0]->getPlayerId();
    for (const Server_Card *source :
         {static_cast<const Server_Card *>(sigil), static_cast<const Server_Card *>(nullptr)}) {
        EXPECT_EQ(serverrules::playerProtectedFrom(game, server.library, players[1], source, caster),
                  rules::Match::Yes);
        EXPECT_TRUE(effectsupport::effectPreventsDamage(game, server.library, source, caster, players[1], nullptr, 2,
                                                        false, nullptr));
    }
}

TEST_F(T8P795PlayerKeywordGrants, ProtectedPlayerTakesNoCombatDamage)
{
    startGame();
    ASSERT_NE(place(players[1], "Test Bulwark", ZoneNames::TABLE), nullptr);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    game->setActivePhase(5); // declare attackers
    Command_DeclareAttacker attack;
    attack.set_card_id(bear->getId());
    attack.set_defender_player_id(players[1]->getPlayerId());
    attack.set_defender_card_id(-1);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    game->setActivePhase(6); // declare blockers
    confirm.set_step(Command_ConfirmCombat::BLOCKERS);
    ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    const int life = lifeOf(1);
    Command_DealCombatDamage damage;
    GameEventStorage dealt;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(damage, rc, dealt), Response::RespOk);
    dealt.sendToGame(game);
    EXPECT_EQ(lifeOf(1), life);
}

TEST_F(T8P795PlayerKeywordGrants, ReproachProtectsTheTargetedOpponentUntilTheirNextTurn)
{
    startGame();
    const auto lookup = server.library.find(QStringLiteral("Teferi's Reproach"));
    ASSERT_TRUE(lookup);
    const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(", ").toStdString();
    for (const rules::AbilitySupport &a : support.abilities) {
        EXPECT_TRUE(a.reasons.isEmpty()) << a.reasons.join(", ").toStdString();
    }

    Server_Card *reproach = place(players[0], "Teferi's Reproach", ZoneNames::STACK);
    ASSERT_NE(reproach, nullptr);
    ASSERT_EQ(arrowAtPlayer(players[0], reproach, players[1]), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], reproach), Response::RespOk);

    Server_Card *shock = place(players[0], "Shock", ZoneNames::STACK);
    ASSERT_NE(shock, nullptr);
    const auto refusal = [&](int index) {
        return serverrules::cantTargetPlayerRefusal(game, server.library, players[0], shock, players[index]);
    };
    EXPECT_FALSE(refusal(1).isEmpty());
    EXPECT_TRUE(refusal(0).isEmpty()) << "the Effect's owner is the targeted player, not the caster";
    EXPECT_TRUE(refusal(2).isEmpty());
    const auto prevented = [&](bool combat) {
        return effectsupport::effectPreventsDamage(game, server.library, shock, players[0]->getPlayerId(), players[1],
                                                   nullptr, 2, combat, nullptr);
    };
    EXPECT_TRUE(prevented(false));
    EXPECT_TRUE(prevented(true));

    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_TRUE(refusal(1).isEmpty()) << "it ends as their turn begins";
    EXPECT_FALSE(prevented(false));
}

TEST_F(T8P795PlayerKeywordGrants, UndoingReproachRemovesTheProtection)
{
    startGame();
    Server_Card *reproach = place(players[0], "Teferi's Reproach", ZoneNames::STACK);
    ASSERT_NE(reproach, nullptr);
    ASSERT_EQ(arrowAtPlayer(players[0], reproach, players[1]), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], reproach), Response::RespOk);
    Server_Card *sigil = place(players[0], "Test Sigil", ZoneNames::TABLE);
    ASSERT_NE(sigil, nullptr);
    const auto protectedNow = [&] {
        return serverrules::playerProtectedFrom(game, server.library, players[1], sigil, players[0]->getPlayerId());
    };
    ASSERT_EQ(protectedNow(), rules::Match::Yes);
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    EXPECT_EQ(protectedNow(), rules::Match::No);
}

TEST(T8P795PlayerKeywordStatic, KeywordsTheServerDoesNotEnforceStayManual)
{
    for (const char *kw : {"Piracy", "Shaman's Trance",
                           // Only a mana payment to ignore it can be made (Leonin Arbiter), not a sacrifice.
                           "CantSearchLibrary | IgnoreEffectCost$ Sac<1/Permanent>",
                           "You assign combat damage of each creature attacking you.",
                           "You may pay 0 rather than pay the echo cost for permanents you control."}) {
        const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\nS:Mode$ Continuous | "
                                            "Affected$ You | AddKeyword$ %1 | Description$ x\n")
                                 .arg(QString::fromLatin1(kw));
        const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        EXPECT_FALSE(support.vetoReasons.isEmpty() &&
                     std::all_of(support.abilities.cbegin(), support.abilities.cend(),
                                 [](const rules::AbilitySupport &a) { return a.supported; }))
            << kw;
    }
}
