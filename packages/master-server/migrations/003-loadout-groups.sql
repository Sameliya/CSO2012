-- Keep all existing choices in group A. The class selection is shared.
ALTER TABLE wallets ADD COLUMN active_group smallint NOT NULL DEFAULT 0
    CHECK (active_group BETWEEN 0 AND 2);
ALTER TABLE loadouts
    ADD COLUMN group_id smallint NOT NULL DEFAULT 0 CHECK (group_id BETWEEN 0 AND 2),
    DROP CONSTRAINT loadouts_pkey,
    ADD PRIMARY KEY (character_id, group_id, slot),
    ADD CHECK (slot <> 'class' OR group_id = 0);
