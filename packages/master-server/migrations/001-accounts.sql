CREATE TABLE accounts (
    id integer GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    username varchar(16) NOT NULL CHECK (username ~ '^[A-Za-z0-9_]{4,16}$'),
    username_key text GENERATED ALWAYS AS (lower(username COLLATE "C")) STORED UNIQUE,
    password_hash text NOT NULL CHECK (password_hash LIKE '$argon2id$%'),
    created_at timestamptz NOT NULL DEFAULT now()
);

CREATE TABLE characters (
    id integer GENERATED ALWAYS AS IDENTITY PRIMARY KEY,
    account_id integer NOT NULL UNIQUE REFERENCES accounts(id),
    nickname text UNIQUE,
    created_at timestamptz NOT NULL DEFAULT now()
);

CREATE TABLE wallets (
    character_id integer PRIMARY KEY REFERENCES characters(id),
    points integer NOT NULL DEFAULT 0 CHECK (points >= 0),
    experience integer NOT NULL DEFAULT 0 CHECK (experience >= 0)
);
