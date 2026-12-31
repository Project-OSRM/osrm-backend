@routing @car
Feature: Car - Speed-dependent turn penalties

    Scenario: Take the gradual exit instead of turning sharply at the light
        # Both routes reach the same eastbound road. The ramp has a lower
        # speed limit, but avoids a 101 degree turn between two fast roads.
        Given the profile "car"
        And a grid size of 105 meters
        And the node map
            """
            d
            c
            |     h   e
            |                   f
            | g
            |
            b
            a
            """
        And the nodes
            | node | highway         |
            | c    | traffic_signals |
        And the ways
            | nodes | highway       | oneway | maxspeed |
            | abcd  | motorway      | yes    | 55 mph   |
            | cef   | trunk         | yes    | 55 mph   |
            | bghe  | motorway_link | yes    | 35 mph   |

        When I route I should get
            | from | to | route             |
            | a    | f  | abcd,bghe,cef,cef |

    Scenario Outline: High-speed U-turns with equal driving times under <metric> weighting
        Given the profile file "car" initialized with
        """
        profile.properties.weight_name = '<metric>'
        """
        And a grid size of 100 meters
        And the node map
            """
            a---b

            c---------d

            e---------f
            """
        And the nodes
            | node | highway        |
            | f    | turning_circle |
        And the ways
            | nodes | highway | maxspeed |
            | ab    | primary | 45       |
            | cd    | primary | 70 mph   |
            | ef    | primary | 70 mph   |
        And the query options
            | annotations | duration |

        When I route I should get
            | waypoints | bearings     | a:duration | time  | weight   |
            | a,a       | 90,10 270,10 | 20:20      | 67.4s | 67.4     |
            | c,c       | 90,10 270,10 | 20:20      | 70.2s | <weight> |
            | e,e       | 90,10 270,10 | 20:20      | 55.2s | 55.2     |

        Examples:
            | metric      | weight |
            | routability | 77.5   |
            | duration    | 70.2   |

    Scenario: Accelerating onto the fast road costs more than braking to leave it
        Given the profile file "car" initialized with
        """
        profile.turn_bias = 1
        profile.oncoming_turn_penalty = 0
        """
        And a grid size of 200 meters
        And the node map
            """
            a-b-c
              d
            """
        And the ways
            | nodes | highway | maxspeed |
            | abc   | primary | 70 mph   |
            | bd    | primary | 60       |

        When I route I should get
            | from | to | time        |
            | a    | c  | 16s         |
            | a    | d  | 26.7s +-0.1 |
            | d    | a  | 27.2s +-0.1 |
