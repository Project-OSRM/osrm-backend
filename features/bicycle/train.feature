@routing @bicycle @train
Feature: Bike - Bringing bicycles on trains and subways

    Background:
        Given the profile "bicycle"

    Scenario Outline: Bike - Railways with explicit permission use train mode
        Given the node map
            """
            a 1 b   c 2 d
            """

        And the ways
            | nodes | highway     | railway   | bicycle |
            | ab    | residential |           |         |
            | bc    | (nil)       | <railway> | yes     |
            | cd    | residential |           |         |

        When I route I should get
            | from | to | modes                         |
            | 1    | 2  | cycling,train,cycling,cycling |
            | 2    | 1  | cycling,train,cycling,cycling |

        Examples:
            | railway |
            | rail    |
            | subway  |

    Scenario: Bike - A street that shares a track remains a cycling link
        Then routability should be
            | highway     | railway | bicycle | bothw   |
            | residential | rail    | yes     | cycling |

    Scenario: Bike - Bringing bikes on trains
        Given the node map
            """
            a 1 b   c 2 d   e 3 f   g 4 h
            """

        And the ways
            | nodes | highway | railway | bicycle |
            | ab    | primary |         |         |
            | cd    | primary |         |         |
            | ef    | primary |         |         |
            | gh    | primary |         |         |
            | bc    |         | train   |         |
            | de    |         | train   | yes     |
            | fg    |         | train   | no      |

        When I route I should get
            | from | to | route       |
            | 1    | 2  |             |
            | 2    | 3  | cd,de,ef,ef |
            | 3    | 4  |             |

    Scenario: Bike - Bringing bikes on trains, invalid railway tag is accepted if access specified
        Given the node map
            """
            a 1 b   c 2 d   e 3 f   g 4 h
            """

        And the ways
            | nodes | highway | railway     | bicycle |
            | ab    | primary |             |         |
            | cd    | primary |             |         |
            | ef    | primary |             |         |
            | gh    | primary |             |         |
            | bc    |         | invalid_tag |         |
            | de    |         | invalid_tag | yes     |
            | fg    |         | invalid_tag | no      |

        When I route I should get
            | from | to | route |
            | 1    | 2  |       |
            | 2    | 3  | cd,de,ef|
            | 3    | 4  |       |

    @construction
    Scenario: Bike - Don't route on railways under construction
        Given the node map
            """
            a 1 b   c 2 d
            """

        And the ways
            | nodes | highway | railway      | bicycle |
            | ab    | primary |              |         |
            | cd    | primary |              |         |
            | bc    |         | construction | yes     |

        When I route I should get
            | from | to | route |
            | 1    | 2  |       |
