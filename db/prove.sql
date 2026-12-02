-- @pwngh/money
--
-- Loads money.vectors.json (passed as the psql variable :vectors) and asserts
-- conformance, after checking money.families.json (:families) against the
-- families this carrier implements. Run via `make prove-sql`, which supplies the
-- variables from `npm run emit` output. Requires db/money.sql applied first.

select money.check_families(:'families'::jsonb);
truncate money.vectors;
insert into money.vectors select jsonb_array_elements(:'vectors'::jsonb);
select money.prove();
