@routing @bicycle @train
Feature: Bicycle - Rail service weights and exclusions
    Background:
        Given the profile "bicycle"
        Given a grid size of 200 meters

    Scenario: Boarding once for two legs changes routing weight and keeps travel time
        Given the node map
            """
            a 1 b   c   d 2 e
            """
        And the ways
            | nodes | highway     | railway |
            | ab    | residential |         |
            | bcd   | (nil)       | rail    |
            | de    | residential |         |
        And the relations
            | type  | route | bicycle | node:stop | way: |
            | route | train | yes     | b,c,d     | bcd  |

        # 96 seconds cycling, 288 seconds on the train. Weight = 96 + 288 * 1.5 + 900.
        When I route I should get
            | from | to | time      | weight    |
            | 1    | 2  | 384s +- 1 | 1428 +- 1 |

        Given the query options
            | exclude | train |
        When I route I should get
            | from | to | code    |
            | 1    | 2  | NoRoute |

    Scenario Outline: Profile weights can be tuned independently of train speed
        Given the profile file "bicycle" initialized with
        """
        profile.properties.weight_name = '<name>'
        profile.train_boarding_penalty = 120
        profile.train_weight_multiplier = 2
        """
        Given the node map
            """
            a 1 b   c 2 d
            """
        And the ways
            | nodes | highway     | railway |
            | ab    | residential |         |
            | bc    | (nil)       | rail    |
            | cd    | residential |         |
        And the relations
            | type  | route | bicycle | node:stop | way: |
            | route | train | yes     | b,c       | bc   |

        When I route I should get
            | from | to | time      | weight        |
            | 1    | 2  | 240s +- 1 | <weight> +- 1 |

        Examples:
            | name        | weight |
            | bicycle     | 504    |
            | cyclability | 504    |
            | duration    | 240    |
            | distance    | 800    |

    Scenario: A bicycle detour beats a faster train
        Given the node map
            """
            a 1 b       d 2 e
                |       |
                |       |
                |       |
                f-------g
            """
        And the ways
            | nodes | highway     | railway |
            | ab    | residential |         |
            | bd    | (nil)       | rail    |
            | bfgd  | cycleway    |         |
            | de    | residential |         |
        And the relations
            | type  | route | bicycle | node:stop | way: |
            | route | train | yes     | b,d       | bd   |

        When I route I should get
            | from | to | route         |
            | 1    | 2  | ab,bfgd,de,de |

    Scenario Outline: Train and ferry exclusions apply independently to the same graph
        Given the node map
            """
            a 1 b   c   d 2 e
                    f
            """
        And the ways
            | nodes | highway     | railway | route | duration |
            | ab    | residential |         |       |          |
            | bcd   | (nil)       | subway  |       |          |
            | bfd   | (nil)       |         | ferry | 01:00:00 |
            | de    | residential |         |       |          |
        And the relations
            | type  | route  | bicycle | node:stop | way: |
            | route | subway | yes     | b,d       | bcd  |

        Given the query options
            | exclude | <exclude> |
        When I route I should get
            | from | to | code   | modes   |
            | 1    | 2  | <code> | <modes> |

        Examples:
            | exclude     | code    | modes                         |
            | train       | Ok      | cycling,ferry,cycling,cycling |
            | ferry       | Ok      | cycling,train,cycling,cycling |
            | train,ferry | NoRoute |                               |
