@routing @surface @bicycle
Feature: Bike - Surfaces

    Background:
        Given the profile "bicycle"

    Scenario: Bicycle - Slow surfaces
        Then routability should be
            | highway  | surface               | bothw   |
            | cycleway |                       | 48 s    |
            | cycleway | asphalt               | 47.9 s  |
            | cycleway | chipseal              | 48 s    |
            | cycleway | concrete              | 48 s    |
            | cycleway | concrete:lanes        | 48 s    |
            | cycleway | cobblestone:flattened | 72 s    |
            | cycleway | paving_stones         | 72 s    |
            | cycleway | wood                  | 72 s    |
            | cycleway | metal                 | 72 s    |
            | cycleway | compacted             | 72 s    |
            | cycleway | fine_gravel           | 72 s    |
            | cycleway | ground                | 72 s    |
            | cycleway | dirt                  | 90 s    |
            | cycleway | cobblestone           | 102.9 s |
            | cycleway | gravel                | 120 s   |
            | cycleway | pebblestone           | 120 s   |
            | cycleway | grass_paver           | 120 s   |
            | cycleway | dirt                  | 90 s    |
            | cycleway | earth                 | 120 s   |
            | cycleway | laterite              | 144 s   |
            | cycleway | grass                 | 120 s   |
            | cycleway | mud                   | 240 s   |
            | cycleway | sand                  | 240 s   |
            | cycleway | woodchips             | 240 s   |
            | cycleway | sett                  | 80 s    |

    Scenario: Bicycle - Brick paving has the same speed cap as paving stones
        Then routability should be
            | highway     | surface       | material | bothw   |
            | residential | asphalt       |          | 15 km/h |
            | residential | bricks        |          | 10 km/h |
            | residential | paving_stones | brick    | 10 km/h |

    Scenario: Bicycle - Clay has the same speed cap as unpaved roads
        Then routability should be
            | highway     | surface  | bothw   |
            | residential | asphalt  | 15 km/h |
            | residential | unpaved  | 6 km/h  |
            | residential | clay     | 6 km/h  |
            | residential | laterite | 5 km/h  |
            | residential | mud      | 3 km/h  |

    Scenario: Bicycle - Unhewn cobblestone has the same speed cap as cobblestone
        Then routability should be
            | highway     | surface            | bothw         |
            | residential | asphalt            | 48 s +-0.2    |
            | residential | cobblestone        | 102.9 s +-0.2 |
            | residential | unhewn_cobblestone | 102.9 s +-0.2 |
            | residential | sett               | 80 s +-0.2    |

    Scenario: Bicycle - Concrete lanes cap a faster configured cycling speed
        Given the profile file "bicycle" initialized with
        """
        profile.bicycle_speeds.cycleway = 20
        """
        Then routability should be
            | highway  | surface        | bothw         |
            | cycleway |                | 36 s +-0.2    |
            | cycleway | concrete:lanes | 48 s +-0.2    |

    Scenario: Bicycle - Stone and winter surfaces limit speed in both directions
        Then routability should be
            | highway     | surface     | bothw       |
            | residential | asphalt     | 48 s +-0.2  |
            | residential | dirt        | 90 s +-0.2  |
            | residential | snow        | 90 s +-0.2  |
            | residential | pebblestone | 120 s +-0.2 |
            | residential | stone       | 120 s +-0.2 |
            | residential | rock        | 180 s +-0.2 |
            | residential | rocky       | 180 s +-0.2 |
            | residential | ice         | 240 s +-0.2 |
            | residential | mud         | 240 s +-0.2 |

    Scenario: Bicycle - Surface caps respect slower speeds and apply when pushing
        Then routability should be
            | highway     | surface | bicycle  | maxspeed | bothw       |
            | residential | stone   |          | 3        | 240 s +-0.2 |
            | residential | snow    | dismount |          | 180 s +-0.2 |
            | residential | ice     | dismount |          | 240 s +-0.2 |

    Scenario: Bicycle - Good surfaces on small paths
        Then routability should be
        | highway  | surface | bothw  |
        | cycleway |         | 48 s   |
        | path     |         | 55.3 s |
        | track    |         | 60 s   |
        | track    | asphalt | 60 s   |
        | path     | asphalt | 55.4 s |

    Scenario: Bicycle - Surfaces should not make unknown ways routable
        Then routability should be
        | highway  | surface | bothw |
        | cycleway |         | 48 s  |
        | nosense  |         |       |
        | nosense  | asphalt |       |

    Scenario: Bicycle - Surfaces should not increase speed when pushing bikes
      Given the node map
         """
         a b
         c d
         """

      And the ways
        | nodes | highway | oneway | surface |
        | ab    | primary | yes    | asphalt |
        | cd    | footway |        | asphalt |

      When I route I should get
        | from | to | route | modes                     | speed   |
        | a    | b  | ab,ab | cycling,cycling           | 15 km/h |
        | b    | a  | ab,ab | pushing bike,pushing bike | 4 km/h  |
        | c    | d  | cd,cd | pushing bike,pushing bike | 4 km/h  |
        | d    | c  | cd,cd | pushing bike,pushing bike | 4 km/h  |
