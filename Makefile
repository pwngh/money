PGDATABASE ?= postgres
export PGDATABASE

# Compilers for prove-c, each run under AddressSanitizer and UBSan.
PROVE_C_CC ?= gcc clang
PROVE_C_FLAGS = -std=c99 -pedantic -Wall -Wextra -Werror -g -O1 \
	-fno-omit-frame-pointer -fsanitize=address,undefined \
	-fno-sanitize-recover=all

test:
	npm test

build:
	npm run build

check:
	npm run check

emit:
	npm run emit -- out

bench:
	node scripts/fold.bench.ts

sync:
	node scripts/sync.ts

prove-sql:
	npm run emit -- out
	psql -v ON_ERROR_STOP=1 -f out/money.sql
	psql -v ON_ERROR_STOP=1 -v vectors="$$(cat out/money.vectors.json)" \
		-v families="$$(cat out/money.families.json)" -f db/prove.sql

install-mysql:
	npm run emit -- out
	mysql $(MYSQLFLAGS) < out/money.mysql.sql

prove-csharp:
	npm run emit -- out
	dotnet run --project carriers/csharp -- out/money.vectors.json

prove-c:
	npm run emit -- out
	for cc in $(PROVE_C_CC); do \
		echo "$$cc" && \
		$$cc $(PROVE_C_FLAGS) $(CFLAGS) carriers/c/money.c carriers/c/prove.c \
			-o out/prove-c-$$cc && \
		./out/prove-c-$$cc out || exit 1; \
	done

.PHONY: test build check emit bench sync prove-sql install-mysql prove-csharp \
	prove-c
