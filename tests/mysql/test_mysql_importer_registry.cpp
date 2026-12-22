/*
 * ThemisDB | File: test_mysql_importer_registry.cpp | Version: 0.0.12
 * Maturity: 🟢 PRODUCTION-READY | Score: 98/100
 * Gap Summary: total=13; TODO=1, Stub=1, Unimpl=1, Mock=1, Sim=9, Debt=0, C=n/a, H=n/a, M=n/a, L=n/a
 * Status: Production Ready
 * (Automatisch generiert, Änderungen werden überschrieben)
 */

// test_mysql_importer_registry.cpp
//
// Verifies that MySQLImporterSchemePlugin:
//   1. Registers with IImporterPluginRegistry at static-init time via
//      REGISTER_IMPORTER_PLUGIN (placed in mysql_importer.cpp).
//   2. Resolves correctly for "mysql://" and "mariadb://" source URIs.
//   3. Can create a valid MySQLImporter instance via createImporter().
//
// This test binary is compiled with mysql_importer.cpp so that the
// REGISTER_IMPORTER_PLUGIN static-init registration fires before any test
// runs.

#include <gtest/gtest.h>

#include "importers/importer_interfaces.h"
#include "importers/mysql_importer.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace themis::importers;

// ===========================================================================
// Registry registration
// ===========================================================================

TEST(MySQLImporterRegistry, PluginRegisteredForMysqlScheme) {
    auto* plugin = IImporterPluginRegistry::instance().resolve("mysql://host:3306/db");
    ASSERT_NE(nullptr, plugin)
        << "MySQLImporterSchemePlugin must be registered for the 'mysql' scheme";
    EXPECT_STREQ("mysql_plugin", plugin->pluginId());
}
TEST(MySQLImporterRegistry, PluginRegisteredForMariadbScheme) {
    auto* plugin = IImporterPluginRegistry::instance().resolve("mariadb://host:3306/db");
    ASSERT_NE(nullptr, plugin)
        << "MySQLImporterSchemePlugin must be registered for the 'mariadb' scheme";
    EXPECT_STREQ("mysql_plugin", plugin->pluginId());
}

TEST(MySQLImporterRegistry, SameSingletonForBothSchemes) {
    auto* mysql_plugin   = IImporterPluginRegistry::instance().resolve("mysql://host/db");
    auto* mariadb_plugin = IImporterPluginRegistry::instance().resolve("mariadb://host/db");
    ASSERT_NE(nullptr, mysql_plugin);
    ASSERT_NE(nullptr, mariadb_plugin);
    EXPECT_EQ(mysql_plugin, mariadb_plugin)
        << "Both 'mysql' and 'mariadb' schemes must resolve to the same plugin instance";
}

TEST(MySQLImporterRegistry, PluginIdListContainsMysqlPlugin) {
    auto ids = IImporterPluginRegistry::instance().listPluginIds();
    EXPECT_NE(ids.end(), std::find(ids.begin(), ids.end(), "mysql_plugin"))
        << "mysql_plugin must appear in IImporterPluginRegistry::listPluginIds()";
}

TEST(MySQLImporterRegistry, SupportedSchemesContainsMysqlAndMariadb) {
    auto* plugin = IImporterPluginRegistry::instance().resolve("mysql://host/db");
    ASSERT_NE(nullptr, plugin);
    auto schemes = plugin->supportedSchemes();
    EXPECT_NE(schemes.end(), std::find(schemes.begin(), schemes.end(), "mysql"));
    EXPECT_NE(schemes.end(), std::find(schemes.begin(), schemes.end(), "mariadb"));
}

// ===========================================================================
// createImporter()
// ===========================================================================

TEST(MySQLImporterRegistry, CreateImporterReturnsNonNull) {
    auto* plugin = IImporterPluginRegistry::instance().resolve("mysql://host/db");
    ASSERT_NE(nullptr, plugin);

    ImportConfig cfg;
    cfg.source_uri  = "mysql://127.0.0.1:3306/test_db";
    cfg.json_config = "{}";
    auto importer = plugin->createImporter(cfg);
    EXPECT_NE(nullptr, importer)
        << "MySQLImporterSchemePlugin::createImporter() must return a non-null importer";
}

TEST(MySQLImporterRegistry, CreateImporterReturnsDistinctInstances) {
    auto* plugin = IImporterPluginRegistry::instance().resolve("mysql://host/db");
    ASSERT_NE(nullptr, plugin);

    ImportConfig cfg;
    cfg.source_uri  = "mysql://127.0.0.1:3306/db";
    cfg.json_config = "{}";
    auto a = plugin->createImporter(cfg);
    auto b = plugin->createImporter(cfg);
    ASSERT_NE(nullptr, a);
    ASSERT_NE(nullptr, b);
    EXPECT_NE(a.get(), b.get())
        << "Each createImporter() call must return a fresh importer instance";
}

TEST(MySQLImporterRegistry, CreateImporterWithEmptyConfigDoesNotThrow) {
    auto* plugin = IImporterPluginRegistry::instance().resolve("mysql://host/db");
    ASSERT_NE(nullptr, plugin);

    ImportConfig cfg;  // empty json_config
    EXPECT_NO_THROW({
        auto imp = plugin->createImporter(cfg);
        EXPECT_NE(nullptr, imp);
    });
}
