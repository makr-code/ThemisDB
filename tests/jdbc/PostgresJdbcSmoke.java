import java.math.BigDecimal;
import java.sql.Connection;
import java.sql.Date;
import java.sql.DriverManager;
import java.sql.PreparedStatement;
import java.sql.ResultSet;
import java.sql.Statement;
import java.sql.Timestamp;
import java.sql.Types;

public final class PostgresJdbcSmoke {
    private static void require(boolean condition, String message) {
        if (!condition) {
            throw new IllegalStateException(message);
        }
    }

    public static void main(String[] args) throws Exception {
        if (args.length != 3 && args.length != 4) {
            throw new IllegalArgumentException(
                    "usage: PostgresJdbcSmoke <jdbc-url> <user> <expected-server-identity> " +
                    "[expected-source-revision]");
        }
        Class.forName("org.postgresql.Driver");
        try (Connection connection = DriverManager.getConnection(args[0], args[1], "")) {
            require(!connection.isClosed(), "JDBC connection is closed");
            String serverIdentity;
            try (Statement statement = connection.createStatement();
                 ResultSet rows = statement.executeQuery("SELECT version()")) {
                require(rows.next(), "SELECT version() returned no row");
                serverIdentity = rows.getString(1);
                require(serverIdentity != null &&
                                serverIdentity.contains(args[2]),
                        "server identity does not contain the expected marker");
                require(!rows.next(), "SELECT version() returned an extra row");
            }
            System.out.println("JDBC_EXPECTED_SERVER_IDENTITY=" + args[2]);
            System.out.println("JDBC_SERVER_IDENTITY=" +
                    serverIdentity.replace('\r', ' ').replace('\n', ' '));
            if (args.length == 4) {
                System.out.println("JDBC_EXPECTED_SERVER_SOURCE_REVISION=" + args[3]);
            }

            try (PreparedStatement ddl = connection.prepareStatement(
                    "CREATE TABLE jdbc_smoke_types (" +
                    "id BIGINT PRIMARY KEY, enabled BOOLEAN NOT NULL, " +
                    "small_value SMALLINT NOT NULL, medium_value INTEGER NOT NULL, " +
                    "large_value BIGINT NOT NULL, real_value REAL NOT NULL, " +
                    "double_value DOUBLE PRECISION NOT NULL, " +
                    "decimal_value NUMERIC(23,3) NOT NULL, text_value TEXT NOT NULL, " +
                    "varchar_value VARCHAR(32) NOT NULL, date_value DATE NOT NULL, " +
                    "timestamp_value TIMESTAMP NOT NULL, nullable_value TEXT)")) {
                ddl.execute();
            }

            final Date expectedDate = Date.valueOf("2024-02-29");
            final Timestamp expectedTimestamp = Timestamp.valueOf("2024-02-29 23:59:59.123456");
            final BigDecimal expectedDecimal =
                    new BigDecimal("12345678901234567890.123");
            try (PreparedStatement insert = connection.prepareStatement(
                    "INSERT INTO jdbc_smoke_types " +
                    "(id, enabled, small_value, medium_value, large_value, real_value, " +
                    "double_value, decimal_value, text_value, varchar_value, date_value, " +
                    "timestamp_value, nullable_value) " +
                    "VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)")) {
                insert.setLong(1, 7L);
                insert.setBoolean(2, true);
                insert.setShort(3, (short) -123);
                insert.setInt(4, 123456);
                insert.setLong(5, -9223372036854775800L);
                insert.setFloat(6, 1.25F);
                insert.setDouble(7, -9.5D);
                insert.setBigDecimal(8, expectedDecimal);
                insert.setString(9, "postgres-jdbc");
                insert.setString(10, "jdbc");
                insert.setDate(11, expectedDate);
                insert.setTimestamp(12, expectedTimestamp);
                insert.setNull(13, Types.VARCHAR);
                require(insert.executeUpdate() == 1, "prepared INSERT row count is not 1");
            }

            try (PreparedStatement update = connection.prepareStatement(
                    "UPDATE jdbc_smoke_types SET varchar_value = ? WHERE id = ?")) {
                update.setString(1, "updated");
                update.setLong(2, 7L);
                require(update.executeUpdate() == 1, "prepared UPDATE row count is not 1");
            }

            try (PreparedStatement select = connection.prepareStatement(
                    "SELECT id, enabled, small_value, medium_value, large_value, " +
                    "real_value, double_value, decimal_value, text_value, varchar_value, " +
                    "date_value, timestamp_value, nullable_value " +
                    "FROM jdbc_smoke_types WHERE id = ?")) {
                select.setLong(1, 7L);
                try (ResultSet rows = select.executeQuery()) {
                    require(rows.next(), "prepared SELECT returned no row");
                    require(rows.getLong(1) == 7L, "BIGINT round trip failed");
                    require(rows.getBoolean(2), "BOOLEAN round trip failed");
                    require(rows.getShort(3) == -123, "SMALLINT round trip failed");
                    require(rows.getInt(4) == 123456, "INTEGER round trip failed");
                    require(rows.getLong(5) == -9223372036854775800L, "BIGINT extreme failed");
                    require(Float.compare(rows.getFloat(6), 1.25F) == 0, "REAL round trip failed");
                    require(Double.compare(rows.getDouble(7), -9.5D) == 0, "DOUBLE round trip failed");
                    final BigDecimal actualDecimal = rows.getBigDecimal(8);
                    require(expectedDecimal.equals(actualDecimal),
                            "NUMERIC precision/scale round trip failed");
                    require(rows.getMetaData().getPrecision(8) == 23,
                            "NUMERIC precision metadata failed");
                    require(rows.getMetaData().getScale(8) == 3,
                            "NUMERIC scale metadata failed");
                    require("postgres-jdbc".equals(rows.getString(9)), "TEXT round trip failed");
                    require("updated".equals(rows.getString(10)), "VARCHAR round trip failed");
                    require(expectedDate.equals(rows.getDate(11)), "DATE round trip failed");
                    require(expectedTimestamp.equals(rows.getTimestamp(12)),
                            "TIMESTAMP round trip failed");
                    rows.getString(13);
                    require(rows.wasNull(), "SQL NULL did not remain NULL");
                    require(!rows.next(), "prepared SELECT returned an extra row");
                }
            }
            try (Statement statement = connection.createStatement();
                 ResultSet rows = statement.executeQuery("SELECT id FROM jdbc_smoke_types WHERE id = 7")) {
                require(rows.next(), "simple SELECT did not find the prepared write");
            }
        }
        System.out.println("JDBC_SMOKE_OK");
    }
}
