ALTER TABLE wallets ALTER COLUMN experience TYPE bigint;

CREATE TABLE inventory (
    character_id integer NOT NULL REFERENCES characters(id),
    item_id integer NOT NULL CHECK (item_id > 0),
    quantity integer NOT NULL DEFAULT 1 CHECK (quantity > 0),
    expires_at timestamptz,
    PRIMARY KEY (character_id, item_id)
);

CREATE TABLE loadouts (
    character_id integer NOT NULL,
    slot text NOT NULL CHECK (slot IN ('class', 'primary', 'secondary', 'knife', 'throwable')),
    item_id integer NOT NULL,
    PRIMARY KEY (character_id, slot),
    FOREIGN KEY (character_id, item_id) REFERENCES inventory(character_id, item_id) ON DELETE CASCADE
);

-- The five nonzero fields in the verified DefaultItems.csv. Reuse this path for upgrades.
CREATE FUNCTION initial_equipment(player integer) RETURNS void
LANGUAGE sql AS $$
    WITH initial(slot, item_id) AS (VALUES
        ('class', 49), ('primary', 36), ('secondary', 6), ('knife', 161), ('throwable', 31)
    ), granted AS (
        INSERT INTO inventory(character_id, item_id)
        SELECT player, item_id FROM initial ON CONFLICT DO NOTHING
        RETURNING item_id
    )
    INSERT INTO loadouts(character_id, slot, item_id)
    SELECT player, slot, item_id FROM initial JOIN granted USING (item_id)
    ON CONFLICT DO NOTHING;
$$;

SELECT initial_equipment(id) FROM characters;
CREATE FUNCTION grant_initial_equipment() RETURNS trigger
LANGUAGE plpgsql AS $$
BEGIN
    PERFORM initial_equipment(NEW.id);
    RETURN NEW;
END;
$$;
CREATE TRIGGER new_character_equipment AFTER INSERT ON characters
FOR EACH ROW EXECUTE FUNCTION grant_initial_equipment();

CREATE TABLE matches (
    id uuid PRIMARY KEY,
    instance_id text NOT NULL,
    mode_id integer NOT NULL,
    map_id integer NOT NULL,
    rules text NOT NULL,
    registered_at timestamptz NOT NULL DEFAULT now(),
    final_report jsonb,
    completed_at timestamptz,
    CHECK ((final_report IS NULL) = (completed_at IS NULL))
);

CREATE TABLE participants (
    match_id uuid NOT NULL REFERENCES matches(id),
    character_id integer NOT NULL REFERENCES characters(id),
    PRIMARY KEY (match_id, character_id)
);

CREATE TABLE operations (
    character_id integer NOT NULL REFERENCES characters(id),
    operation_id uuid NOT NULL,
    kind text NOT NULL CHECK (kind IN ('purchase', 'draw', 'reward')),
    matched_game uuid,
    request jsonb NOT NULL,
    receipt jsonb NOT NULL,
    points_delta integer NOT NULL,
    experience_delta bigint NOT NULL DEFAULT 0,
    applied_at timestamptz NOT NULL DEFAULT now(),
    PRIMARY KEY (character_id, operation_id),
    UNIQUE (matched_game, character_id),
    FOREIGN KEY (matched_game, character_id) REFERENCES participants(match_id, character_id),
    CHECK ((kind = 'reward') = (matched_game IS NOT NULL))
);
