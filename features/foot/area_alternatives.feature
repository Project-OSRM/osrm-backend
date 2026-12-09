@routing @foot @area @alternative
Feature: Foot - Alternatives for a leg across a pedestrian area

    # A leg that begins and ends on one plaza is answered with the geodesic across the plaza.
    # Every alternative of such a request runs between the same two coordinates, so each
    # would be overwritten with that same line.  The geodesic is the shortest path through
    # the plaza, so the request has one route and no alternative.
    #
    # With only one end on the plaza no geodesic replaces the leg.  The searched routes
    # differ outside the plaza and are all kept, each with the walk between the point on
    # the plaza and the vertex it snapped to.

    Background:
        Given the profile "foot_area"
        Given a grid size of 50 meters
        Given the query options
            | alternatives | true |

    Scenario: Foot - No duplicate alternatives between two points on one plaza
        Given the node map
            """
              n-----m
              |     |
            e-a-----b-f
              |     |
              | x y |
            h-d-----c-g
              |     |
              o-----p
            """

        And the ways
            | nodes | highway    | area | name  |
            | abcda | pedestrian | yes  | Plaza |
            | anmb  | footway    |      | North |
            | dopc  | footway    |      | South |
            | ea    | footway    |      | A     |
            | bf    | footway    |      | B     |
            | hd    | footway    |      | C     |
            | cg    | footway    |      | D     |

        When I route I should get
            | from | to | distance | alternative |
            | x    | y  | 50.1m    |             |
            | y    | x  | 50.1m    |             |

    Scenario: Foot - Alternatives are kept when only one end is on a plaza
        Given the node map
            """
              a-----b
              |  x  |
            w-d-----c-e--------f
                      |         |
                      g----m----h---------z
                           |
                           j
            """

        And the ways
            | nodes | highway    | area | name  |
            | abcda | pedestrian | yes  | Plaza |
            | wd    | footway    |      | West  |
            | ce    | footway    |      | Exit  |
            | efh   | footway    |      | North |
            | egmh  | footway    |      | South |
            | mj    | footway    |      | Side  |
            | hz    | footway    |      | End   |

        # x snaps to c.  The walk from x to c is 90m, so the route from x is that much
        # longer than the route from c.
        When I route I should get
            | from | to | distance | route               | alternative         |
            | x    | z  | 718.3m   | Exit,North,End,End  | Exit,South,End,End  |
            | z    | x  | 718.3m   | End,North,Exit,Exit | End,South,Exit,Exit |

        When I route I should get
            | from | to | distance |
            | c    | z  | 628.1m   |
            | z    | c  | 628.1m   |
