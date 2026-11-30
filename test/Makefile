test: test_game
	./test_game

test_game: test_game.cpp ../src/game.cpp ../src/game.h
	$(CXX) -std=c++17 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined -o $@ test_game.cpp ../src/game.cpp

clean:
	rm -f test_game
