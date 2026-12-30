/** @file t8_251_spell_and_ability_property_selector_selector_p1_test.cpp
 *  @brief t8-251: spell and ability property selector (part 1): the shared `Spell.<prop>` / `Activated.<prop>`
 *         reader, read by CastWithFlash (`Spell.IsTargeting`, `Spell.XCostLE3`) and by the cost modifiers.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/spell_ability_selector.h>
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
    // CastWithFlash Spell.IsTargeting: flash only while the spell targets a permanent you control.
    {"photo", "Name:Test Photo\nManaCost:2 U U\nTypes:Sorcery\n"
              "S:Mode$ CastWithFlash | ValidCard$ Card.Self | ValidSA$ Spell.IsTargeting Valid Permanent.YouCtrl | "
              "EffectZone$ All | Caster$ You | Description$ flash if it targets your permanent\n"},
    // CastWithFlash Spell.XCostLE3: flash only while X is 3 or less.
    {"scrutiny", "Name:Test Scrutiny\nManaCost:X U U\nTypes:Sorcery\n"
                 "S:Mode$ CastWithFlash | ValidCard$ Card.Self | ValidSA$ Spell.XCostLE3 | EffectZone$ All | "
                 "Caster$ You | Description$ flash if X is 3 or less\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Photo", "Test Scrutiny"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8251SpellAndAbilityPropertySelectorSelectorP1Test : public ::testing::Test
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

    void setPhase(Server_Player *player, int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    /// Draws an arrow from the spell @p spell on the stack to @p target.
    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// The cost PayCost plans for @p spell (preview: nothing is paid), as text.
    static std::string priced(Server_Player *player, const Server_Card *spell)
    {
        GameEventStorage ges;
        ResponseContainer rc(0);
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(true);
        EXPECT_EQ(player->cmdPayCost(cmd, rc, ges), Response::RespOk);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? response->cost() : std::string();
    }
};

TEST_F(T8251SpellAndAbilityPropertySelectorSelectorP1Test, TheSharedSelectorReadsSpellAndAbilityForms)
{
    using rules::Match;
    using rules::SpellAbilityFacts;
    using rules::SpellAbilitySelector;
    const SpellAbilitySelector both = SpellAbilitySelector::parse("Spell,Activated.!ManaAbility");
    EXPECT_TRUE(both.isSupported());
    EXPECT_TRUE(both.namesSpell());
    EXPECT_TRUE(both.namesActivated());
    SpellAbilityFacts spell;
    spell.isSpell = true;
    EXPECT_EQ(both.matches(spell), Match::Yes);
    SpellAbilityFacts ability;
    ability.isActivatedAbility = true;
    EXPECT_EQ(both.matches(ability), Match::Yes);
    ability.isManaAbility = true;
    EXPECT_EQ(both.matches(ability), Match::No);
    EXPECT_EQ(both.matches(SpellAbilityFacts()), Match::No);

    // A cast mode the server never offers is not read: the card keeps its reason instead of a dead permission.
    EXPECT_FALSE(SpellAbilitySelector::parse("Spell.Teamwork").isSupported());
    EXPECT_FALSE(SpellAbilitySelector::parse("Spell.Mutate").isSupported());
}

TEST_F(T8251SpellAndAbilityPropertySelectorSelectorP1Test, XCostIsJudgedWithTheAnnouncedX)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    setPhase(caster, 4); // combat: a sorcery needs flash
    Server_Card *scrutiny = put(caster, "Test Scrutiny", ZoneNames::STACK);
    ASSERT_NE(scrutiny, nullptr);
    const int id = caster->getPlayerId();
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, id, scrutiny, false, 3).isEmpty());
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, id, scrutiny, false, 4).isEmpty());
}

TEST_F(T8251SpellAndAbilityPropertySelectorSelectorP1Test, IsTargetingIsJudgedWithTheArrows)
{
    startGame();
    Server_Player *caster = players[game->getActivePlayer()];
    Server_Player *other = caster == players[0] ? players[1] : players[0];
    setPhase(caster, 4); // combat
    Server_Card *photo = put(caster, "Test Photo", ZoneNames::STACK);
    Server_Card *mine = put(caster, "Test Bear");
    Server_Card *theirs = put(other, "Test Bear");
    ASSERT_NE(photo, nullptr);
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    const int id = caster->getPlayerId();
    // No arrow yet: nothing is known about the targets, so the permission is not refused on a guess.
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, id, photo).isEmpty());
    ASSERT_EQ(arrow(caster, photo, theirs), Response::RespOk);
    EXPECT_FALSE(serverrules::castTimingRefusal(game, server.library, id, photo).isEmpty());
    ASSERT_EQ(arrow(caster, photo, mine), Response::RespOk);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, id, photo).isEmpty());
}

TEST_F(T8251SpellAndAbilityPropertySelectorSelectorP1Test, TheCostModifierReadsTheUnionButKeepsItManual)
{
    const rules::ScriptAbility line = rules::ScriptAbility::parse(
        QStringLiteral("Mode$ RaiseCost | ValidCard$ Card | Activator$ Opponent | "
                       "ValidSpell$ Spell,Activated.!ManaAbility | Amount$ 1 | Condition$ PlayerTurn"));
    const rules::CostModifier mod = rules::CostModifier::parse(line);
    // The shared reader classifies both halves ...
    using rules::Match;
    rules::SpellAbilityFacts spell;
    spell.isSpell = true;
    EXPECT_EQ(mod.validSpellSelector.matches(spell), Match::Yes);
    rules::SpellAbilityFacts ability;
    ability.isActivatedAbility = true;
    EXPECT_EQ(mod.validSpellSelector.matches(ability), Match::Yes);
    ability.isManaAbility = true;
    EXPECT_EQ(mod.validSpellSelector.matches(ability), Match::No);
    // ... but the union stays manual: the ability pricing seam does not run it.
    EXPECT_FALSE(mod.isSupported());
    EXPECT_TRUE(mod.reasons.contains(QStringLiteral("validSpell:Spell,Activated.!ManaAbility")));
}

TEST(NamedCastModesStayManual, MayPlayAndCastWithFlashKeepTheirReason)
{
    const rules::PlayPermissionStatic permission = rules::PlayPermissionStatic::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Card.Self | MayPlay$ True | ValidSA$ Spell.Teamwork | "
                       "AffectedZone$ Graveyard | EffectZone$ Graveyard")));
    EXPECT_FALSE(permission.isSupported());
    EXPECT_TRUE(permission.reasons.contains(QStringLiteral("mayplay:valid-sa")));

    const rules::CastRestrictionStatic teamwork = rules::CastRestrictionStatic::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ CastWithFlash | ValidCard$ Card.Self | ValidSA$ Spell.Teamwork | EffectZone$ All | "
                       "Caster$ You")));
    EXPECT_FALSE(teamwork.isSupported());
    EXPECT_FALSE(teamwork.reasons.filter(QStringLiteral("valid_sa:")).isEmpty());
}

} // namespace
